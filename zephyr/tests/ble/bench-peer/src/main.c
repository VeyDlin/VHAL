/*
 * Test peer for the BleAdapterZephyr GATT client. It is plain Zephyr C, with no VHAL code, so the client is tested against code that
 * is not ours. Its service 0xFFF0 is built with Zephyr's macros, and the central test reads it back through the client.
 *
 * Control characteristic 0xFFF8 (write and write without response), first byte:
 *   1  arm: the link is terminated 50 ms later, and the receiving thread is held for 300 ms, so the central's request that follows
 *      the command is never answered: the central's operation is in flight when the peer disconnects.
 *   2  refuse: the client configuration of 0xFFF6 needs an authenticated link, so the peer refuses its writes with an ATT error.
 *   3  allow: the client configuration of 0xFFF6 is writable again.
 */
#include <zephyr/kernel.h>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/gatt.h>
#include <zephyr/bluetooth/hci.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/printk.h>
#include <string.h>
#include "babblekit/sync.h"
#include "babblekit/testcase.h"


// The two test ids: "peer" serves the bench central, and decides when the central has reported its sync; "peer-once" serves one link
// of another central and decides when that link has ended.
#define SYNC_WAIT_SECONDS 600
// The central writes two sets of 50 values without response: one before its rounds and one after them.
#define WRITES_FROM_CENTRAL 100

static bool onceMode;
static uint32_t connectionsSeen;
static uint32_t disconnectionsSeen;
static uint32_t goodWrites;
static uint32_t badWrites;
K_SEM_DEFINE(decisionSem, 0, 1);
K_THREAD_STACK_DEFINE(syncStack, 2048);
static struct k_thread syncThread;

#define LONG_LEN 200U
#define NOTIFY_COUNT 200U
#define INDICATE_COUNT 20U
#define WRITE_COUNT 50U
#define VALUE_LEN 4U

static uint8_t c1Value[4] = { 'A', 'B', 'C', 'D' };
static uint8_t c2Value[LONG_LEN];
static uint8_t c4Value[20];
static uint8_t c5Expected;
static struct bt_conn *currentConn;
static struct bt_conn *armedConn;
static struct k_work_delayable disconnectWork;
static struct k_sem indicateDone;
static const struct bt_gatt_attr *c6Ccc;
static const struct bt_gatt_attr *c6Value;
static const struct bt_gatt_attr *c7Value;
static bool indicateSent;

// The subscriptions as the configuration callbacks report them, so that no thread asks the stack while it changes them.
static volatile bool notifyWanted;
static volatile bool indicateWanted;
static volatile bool notifyPending;
static const struct bt_gatt_attr *c7Ccc;

static void StartNotifyBurst(void);
static uint8_t peerId;

static ssize_t ReadC1(struct bt_conn *conn, const struct bt_gatt_attr *attr, void *buf, uint16_t len, uint16_t offset)
{
	return bt_gatt_attr_read(conn, attr, buf, len, offset, c1Value, sizeof(c1Value));
}

static ssize_t ReadC2(struct bt_conn *conn, const struct bt_gatt_attr *attr, void *buf, uint16_t len, uint16_t offset)
{
	return bt_gatt_attr_read(conn, attr, buf, len, offset, c2Value, sizeof(c2Value));
}

static ssize_t ReadC3(struct bt_conn *conn, const struct bt_gatt_attr *attr, void *buf, uint16_t len, uint16_t offset)
{
	return bt_gatt_attr_read(conn, attr, buf, len, offset, NULL, 0);
}

static ssize_t ReadC4(struct bt_conn *conn, const struct bt_gatt_attr *attr, void *buf, uint16_t len, uint16_t offset)
{
	return bt_gatt_attr_read(conn, attr, buf, len, offset, c4Value, sizeof(c4Value));
}

static ssize_t WriteC4(struct bt_conn *conn, const struct bt_gatt_attr *attr, const void *buf, uint16_t len, uint16_t offset,
		       uint8_t flags)
{
	ARG_UNUSED(conn);
	ARG_UNUSED(attr);
	ARG_UNUSED(flags);
	if (offset != 0U || len > sizeof(c4Value)) {
		return BT_GATT_ERR(BT_ATT_ERR_INVALID_ATTRIBUTE_LEN);
	}

	memcpy(c4Value, buf, len);
	printk("PEER c4 stored %u\n", len);
	return len;
}

static ssize_t WriteC5(struct bt_conn *conn, const struct bt_gatt_attr *attr, const void *buf, uint16_t len, uint16_t offset,
		       uint8_t flags)
{
	const uint8_t *bytes = buf;
	bool ok = (len == 20U) && (offset == 0U) && (bytes[0] == c5Expected);

	ARG_UNUSED(conn);
	ARG_UNUSED(attr);
	ARG_UNUSED(flags);
	printk("PEER W5 seq %u len %u %s\n", (len > 0U) ? bytes[0] : 0U, len, ok ? "ok" : "BAD");
	if (ok) {
		goodWrites++;
	} else {
		badWrites++;
	}

	if (len > 0U) {
		c5Expected = (uint8_t)(bytes[0] + 1U);
	}

	if (c5Expected == WRITE_COUNT) {
		printk("PEER W5 done\n");
	}

	return len;
}

static void DisconnectHandler(struct k_work *work)
{
	struct bt_conn *conn = armedConn;

	ARG_UNUSED(work);
	armedConn = NULL;
	if (conn != NULL) {
		printk("PEER disconnecting\n");
		bt_conn_disconnect(conn, BT_HCI_ERR_REMOTE_USER_TERM_CONN);
		bt_conn_unref(conn);
	}
}

// While the flag is set, the peer refuses the configuration of 0xFFF6 (command 2 sets it, command 3 clears it).
static volatile bool refuseConfiguration;

static ssize_t CccWrite(struct bt_conn *conn, const struct bt_gatt_attr *attr, uint16_t value)
{
	ARG_UNUSED(conn);
	ARG_UNUSED(attr);
	ARG_UNUSED(value);
	if (refuseConfiguration) {
		return BT_GATT_ERR(BT_ATT_ERR_WRITE_NOT_PERMITTED);
	}

	return sizeof(value);
}

static ssize_t WriteCtrl(struct bt_conn *conn, const struct bt_gatt_attr *attr, const void *buf, uint16_t len, uint16_t offset,
			 uint8_t flags)
{
	const uint8_t *bytes = buf;

	ARG_UNUSED(attr);
	ARG_UNUSED(flags);
	if (offset != 0U || len < 1U) {
		return BT_GATT_ERR(BT_ATT_ERR_INVALID_ATTRIBUTE_LEN);
	}

	if (bytes[0] == 1U) {
		if (armedConn != NULL) {
			bt_conn_unref(armedConn);
		}

		armedConn = bt_conn_ref(conn);
		k_work_reschedule(&disconnectWork, K_NO_WAIT);
		printk("PEER armed\n");
		k_sleep(K_MSEC(300));
	} else if (bytes[0] == 2U) {
		refuseConfiguration = true;
		printk("PEER refuse ccc\n");
	} else if (bytes[0] == 3U) {
		refuseConfiguration = false;
		printk("PEER allow ccc\n");
	}

	return len;
}

static void CccChanged(const struct bt_gatt_attr *attr, uint16_t value)
{
	if (attr == c6Ccc) {
		bool wanted = (value & BT_GATT_CCC_NOTIFY) != 0U;

		if (wanted && !notifyWanted) {
			StartNotifyBurst();
		}

		notifyWanted = wanted;
	} else if (attr == c7Ccc) {
		indicateWanted = (value & BT_GATT_CCC_INDICATE) != 0U;
	}

	printk("PEER ccc %u\n", value);
	printk("PEER trace ccc done\n");
}

/* Every part is full, whatever the offset: the value has no end. */
static ssize_t ReadEndless(struct bt_conn *conn, const struct bt_gatt_attr *attr, void *buf, uint16_t len, uint16_t offset)
{
	memset(buf, 0x5A, len);
	return len;
}

/* Two full parts with the MTU of 23. Past the end the answer is an error in place of an empty part. */
static uint8_t exactValue[44];

static ssize_t ReadExact(struct bt_conn *conn, const struct bt_gatt_attr *attr, void *buf, uint16_t len, uint16_t offset)
{
	if (offset >= sizeof(exactValue)) {
		return BT_GATT_ERR(BT_ATT_ERR_INVALID_OFFSET);
	}

	return bt_gatt_attr_read(conn, attr, buf, len, offset, exactValue, sizeof(exactValue));
}

BT_GATT_SERVICE_DEFINE(oddSvc,
	BT_GATT_PRIMARY_SERVICE(BT_UUID_DECLARE_16(0xFFE0)),
	BT_GATT_CHARACTERISTIC(BT_UUID_DECLARE_16(0xFFE1), BT_GATT_CHRC_READ, BT_GATT_PERM_READ, ReadEndless, NULL, NULL),
	BT_GATT_CHARACTERISTIC(BT_UUID_DECLARE_16(0xFFE2), BT_GATT_CHRC_READ, BT_GATT_PERM_READ, ReadExact, NULL, NULL),
);

BT_GATT_SERVICE_DEFINE(testSvc,
	BT_GATT_PRIMARY_SERVICE(BT_UUID_DECLARE_16(0xFFF0)),
	BT_GATT_CHARACTERISTIC(BT_UUID_DECLARE_16(0xFFF1), BT_GATT_CHRC_READ, BT_GATT_PERM_READ, ReadC1, NULL, NULL),
	BT_GATT_CHARACTERISTIC(BT_UUID_DECLARE_16(0xFFF2), BT_GATT_CHRC_READ, BT_GATT_PERM_READ, ReadC2, NULL, NULL),
	BT_GATT_CHARACTERISTIC(BT_UUID_DECLARE_16(0xFFF3), BT_GATT_CHRC_READ, BT_GATT_PERM_READ, ReadC3, NULL, NULL),
	BT_GATT_CHARACTERISTIC(BT_UUID_DECLARE_16(0xFFF4), BT_GATT_CHRC_READ | BT_GATT_CHRC_WRITE,
			       BT_GATT_PERM_READ | BT_GATT_PERM_WRITE, ReadC4, WriteC4, NULL),
	BT_GATT_CHARACTERISTIC(BT_UUID_DECLARE_16(0xFFF5), BT_GATT_CHRC_WRITE_WITHOUT_RESP, BT_GATT_PERM_WRITE, NULL, WriteC5, NULL),
	BT_GATT_CHARACTERISTIC(BT_UUID_DECLARE_16(0xFFF6), BT_GATT_CHRC_NOTIFY, BT_GATT_PERM_NONE, NULL, NULL, NULL),
	BT_GATT_CCC_WITH_WRITE_CB(CccChanged, CccWrite, BT_GATT_PERM_READ | BT_GATT_PERM_WRITE),
	BT_GATT_CHARACTERISTIC(BT_UUID_DECLARE_16(0xFFF7), BT_GATT_CHRC_INDICATE, BT_GATT_PERM_NONE, NULL, NULL, NULL),
	BT_GATT_CCC(CccChanged, BT_GATT_PERM_READ | BT_GATT_PERM_WRITE),
	BT_GATT_CHARACTERISTIC(BT_UUID_DECLARE_16(0xFFF8), BT_GATT_CHRC_WRITE | BT_GATT_CHRC_WRITE_WITHOUT_RESP,
			       BT_GATT_PERM_WRITE, NULL, WriteCtrl, NULL),
);

static const struct bt_data adData[] = {
	BT_DATA_BYTES(BT_DATA_FLAGS, BT_LE_AD_GENERAL | BT_LE_AD_NO_BREDR),
	BT_DATA(BT_DATA_NAME_COMPLETE, "BleClientPeer", 13),
};

static void StartAdvertising(void)
{
	struct bt_le_adv_param advParam = BT_LE_ADV_PARAM_INIT(BT_LE_ADV_OPT_CONN | BT_LE_ADV_OPT_USE_IDENTITY,
							       BT_GAP_ADV_FAST_INT_MIN_2, BT_GAP_ADV_FAST_INT_MAX_2, NULL);
	int err;

	advParam.id = peerId;
	err = bt_le_adv_start(&advParam, adData, ARRAY_SIZE(adData), NULL, 0);
	printk("PEER adv start %d\n", err);
}

static void Connected(struct bt_conn *conn, uint8_t err)
{
	if (err != 0U) {
		printk("PEER connect err %u\n", err);
		return;
	}

	if (currentConn != NULL) {
		bt_conn_unref(currentConn);
	}

	currentConn = bt_conn_ref(conn);
	notifyPending = false;
	indicateSent = false;
	c5Expected = 0U;
	connectionsSeen++;
	if (onceMode && connectionsSeen > 1U) {
		TEST_FAIL("bench peer: a second connection in the once test");
	}

	printk("PEER connected\n");
}

static void Disconnected(struct bt_conn *conn, uint8_t reason)
{
	ARG_UNUSED(conn);
	printk("PEER disconnected %u\n", reason);
	notifyWanted = false;
	indicateWanted = false;
	disconnectionsSeen++;
	if (currentConn != NULL) {
		bt_conn_unref(currentConn);
		currentConn = NULL;
	}

	if (onceMode && disconnectionsSeen == 1U && connectionsSeen == 1U) {
		k_sem_give(&decisionSem);
	}
}

static void Recycled(void)
{
	StartAdvertising();
}

static struct bt_conn_cb connCb = {
	.connected = Connected,
	.disconnected = Disconnected,
	.recycled = Recycled,
};

// The burst of notifications runs on the system work queue, one value per completion of the previous one (the sent callback), as
// Zephyr's own notify tests do. A value that cannot be queued yet is retried in 1 ms.
// The parameters belong to the stack until the value is sent (the sent callback), so they are not reused before it.
static struct bt_gatt_notify_params notifyParams;
static uint8_t notifyValue[VALUE_LEN];
static uint32_t notifyIndex;
static struct k_work_delayable notifyWork;

static void NotifySent(struct bt_conn *conn, void *userData)
{
	ARG_UNUSED(conn);
	ARG_UNUSED(userData);
	notifyPending = false;
	k_work_reschedule(&notifyWork, K_NO_WAIT);
}

static void NotifyStep(struct k_work *work)
{
	struct bt_conn *conn = currentConn;
	int err;

	ARG_UNUSED(work);
	if (conn == NULL || !notifyWanted || notifyIndex >= NOTIFY_COUNT) {
		return;
	}

	if (notifyPending) {
		k_work_reschedule(&notifyWork, K_MSEC(1));
		return;
	}

	sys_put_le32(notifyIndex, notifyValue);
	memset(&notifyParams, 0, sizeof(notifyParams));
	notifyParams.attr = c6Value;
	notifyParams.data = notifyValue;
	notifyParams.len = sizeof(notifyValue);
	notifyParams.func = NotifySent;
	notifyPending = true;
	err = bt_gatt_notify_cb(conn, &notifyParams);
	if (err == -ENOMEM) {
		notifyPending = false;
		k_work_reschedule(&notifyWork, K_MSEC(1));
		return;
	}

	if (err != 0) {
		notifyPending = false;
		printk("PEER notify err %d at %u\n", err, (unsigned int)notifyIndex);
		return;
	}

	notifyIndex++;
	if (notifyIndex == NOTIFY_COUNT) {
		printk("PEER notify burst sent\n");
	}
}

// Starts a burst when the subscription starts. The start waits until the stack has handled the configuration write.
static void StartNotifyBurst(void)
{
	notifyIndex = 0U;
	k_work_reschedule(&notifyWork, K_MSEC(500));
}

static void IndicateConfirmed(struct bt_conn *conn, struct bt_gatt_indicate_params *params, uint8_t err)
{
	ARG_UNUSED(conn);
	ARG_UNUSED(params);
	if (err != 0U) {
		printk("PEER indication error %u\n", err);
	}

	k_sem_give(&indicateDone);
}

static void IndicateThread(void *p1, void *p2, void *p3)
{
	static struct bt_gatt_indicate_params params;
	static uint8_t value[VALUE_LEN];

	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);
	while (true) {
		struct bt_conn *conn = currentConn;
		bool subscribed = (conn != NULL) && indicateWanted;

		if (subscribed && !indicateSent) {
			indicateSent = true;
			for (uint32_t i = 0U; i < INDICATE_COUNT; i++) {
				int err;

				sys_put_le32(i, value);
				memset(&params, 0, sizeof(params));
				params.attr = c7Value;
				params.func = IndicateConfirmed;
				params.data = value;
				params.len = sizeof(value);
				err = bt_gatt_indicate(conn, &params);
				if (err != 0) {
					printk("PEER indicate err %d\n", err);
					break;
				}

				if (k_sem_take(&indicateDone, K_SECONDS(5)) != 0) {
					printk("PEER indication confirm timeout\n");
					break;
				}
			}

			printk("PEER indication burst sent\n");
		} else if (!subscribed) {
			indicateSent = false;
		}

		k_sleep(K_MSEC(20));
	}
}

K_THREAD_DEFINE(indicateTid, 8192, IndicateThread, NULL, NULL, NULL, 7, 0, 0);

static void PeerMain(void)
{
	bt_addr_le_t addr = { .type = BT_ADDR_LE_RANDOM, .a.val = { 0x01, 0x00, 0x00, 0x00, 0x00, 0xC1 } };
	int err;

	printk("PEER start\n");
	k_work_init_delayable(&disconnectWork, DisconnectHandler);
	k_work_init_delayable(&notifyWork, NotifyStep);
	k_sem_init(&indicateDone, 0, 1);
	// The attributes of the service, in the order of the definition: the service declaration is 0, each characteristic has its
	// declaration and value, and the notify and indicate values are followed by their configurations.
	c6Value = &testSvc.attrs[12];
	c6Ccc = &testSvc.attrs[13];
	c7Value = &testSvc.attrs[15];
	c7Ccc = &testSvc.attrs[16];
	printk("PEER attrs %p count %u c6 %p c7 %p\n", (void *)testSvc.attrs, (unsigned int)testSvc.attr_count,
	       (void *)c6Value, (void *)c7Value);
	memset(c2Value, 0, sizeof(c2Value));
	for (uint16_t i = 0U; i < LONG_LEN; i++) {
		c2Value[i] = (uint8_t)i;
	}

	err = bt_enable(NULL);
	if (err != 0) {
		printk("PEER bt_enable %d\n", err);
		return;
	}

	peerId = (uint8_t)bt_id_create(&addr, NULL);
	printk("PEER id %d\n", (int)peerId);

	bt_conn_cb_register(&connCb);
	printk("PEER identity %u\n", peerId);
	StartAdvertising();

	if (k_sem_take(&decisionSem, K_SECONDS(SYNC_WAIT_SECONDS)) != 0) {
		TEST_FAIL("bench peer: no decision within %u s", SYNC_WAIT_SECONDS);
	}

	TEST_PASS_AND_EXIT("bench peer: %u connections, %u disconnections, %u writes in order", connectionsSeen, disconnectionsSeen, goodWrites);
}


// Runs in its own thread. It waits for the bench central's sync, which the central sends after its last check, and then checks the
// links and the writes the peer has counted.
static void WaitForCentral(void *first, void *second, void *third)
{
	ARG_UNUSED(first);
	ARG_UNUSED(second);
	ARG_UNUSED(third);
	bk_sync_wait();

	// The central's last disconnect can be reported after its sync, so the links are compared once every link has ended.
	for (uint32_t waited = 0U; connectionsSeen != disconnectionsSeen && waited < 10000U; waited += 10U) {
		k_sleep(K_MSEC(10));
	}

	if (connectionsSeen == 0U || connectionsSeen != disconnectionsSeen) {
		TEST_FAIL("bench peer: %u connections and %u disconnections when the central reported", connectionsSeen, disconnectionsSeen);
	}

	if (goodWrites != WRITES_FROM_CENTRAL || badWrites != 0U) {
		TEST_FAIL("bench peer: %u writes in order and %u out of order, expected %u in order", goodWrites, badWrites,
			WRITES_FROM_CENTRAL);
	}

	k_sem_give(&decisionSem);
}


static void BenchPeerSync(void)
{
	TEST_START("bench peer sync");
	onceMode = false;
	if (bk_sync_init() != 0) {
		TEST_FAIL("bench peer: the sync channel did not open");
	}

	k_thread_create(&syncThread, syncStack, K_THREAD_STACK_SIZEOF(syncStack), WaitForCentral, NULL, NULL, NULL, 7, 0, K_NO_WAIT);
	PeerMain();
}


static void BenchPeerOnce(void)
{
	TEST_START("bench peer once");
	onceMode = true;
	PeerMain();
}


// The simulator starts the device with -testid=peer or -testid=peer-once, and the test's main runs the peer.
static const struct bst_test_instance testPeer[] = {
	{
		.test_id = "peer",
		.test_main_f = BenchPeerSync,
	},
	{
		.test_id = "peer-once",
		.test_main_f = BenchPeerOnce,
	},
	BSTEST_END_MARKER,
};

static struct bst_test_list *InstallPeer(struct bst_test_list *tests)
{
	return bst_add_tests(tests, testPeer);
}

bst_test_install_t test_installers[] = {
	InstallPeer,
	NULL,
};

int main(void)
{
	bst_main();
	return 0;
}
