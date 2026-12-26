#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>
#include <zephyr/net_buf.h>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/gatt.h>
#include <zephyr/bluetooth/hci.h>
#include <zephyr/settings/settings.h>
#include <errno.h>
#include <string.h>
#include "babblekit/testcase.h"


// The plain central of the suite: a Zephyr host client, with no VHAL code. It scans for the peer by name, connects, and runs the rounds of
// its test id. Each test id has exact expected counts: the connections, the links that were lost and retried, the security results, the
// pairings, the subscriptions and the notifications. The device returns from its test main with its result.

#define NOTIFY_WANTED 5

// The mode of a test id. rounds is the number of links the central makes. expectedLostLinks is the number of links that the peer ends
// before the central's round can go on (each is retried). expectedPairings is the number of pairings that complete, and expectedBonds
// the number of them that keep a bond.
struct Mode {
	const char *testId;
	const char *targetName;
	uint32_t rounds;
	int wrongPasskey;
	int reencrypt;
	int subscribeMode;
	int connectOnly;
	int startDelayMs;
	uint32_t expectedLostLinks;
	uint32_t expectedPairings;
	uint32_t expectedBonds;

	// The milliseconds the device keeps running after its checks, for the bonds that the stack writes later.
	uint32_t settleMs;
};

static const struct Mode modes[] = {
	{ "pass", "SimPeer", 20, 0, 1, 0, 0, 0, 0, 1, 1, 0 },
	{ "fail", "SimPeer", 1, 1, 0, 0, 0, 0, 0, 0, 0, 0 },
	{ "order", "SimPeer", 3, 0, 1, 0, 0, 0, 0, 1, 1, 0 },
	{ "bond", "SimPeer", 6, 0, 1, 0, 0, 0, 0, 1, 1, 0 },
	{ "nobond", "SimPeer", 3, 0, 1, 0, 0, 0, 0, 3, 0, 0 },
	{ "subscribe", "SimPeer", 20, 0, 0, 1, 0, 0, 0, 0, 0, 0 },
	{ "restart", "SimPeer", 5, 0, 1, 0, 0, 0, 1, 1, 1, 0 },
	{ "stop", "SimPeer", 2, 0, 1, 0, 0, 0, 0, 1, 1, 0 },
	{ "twocentrals", "SimPeer", 5, 0, 1, 0, 0, 0, 0, 1, 1, 0 },
	{ "twocentrals-late", "SimPeer", 5, 0, 1, 0, 0, 15000, 0, 1, 1, 0 },
	{ "bond-store", "SimPeer", 1, 0, 1, 0, 0, 0, 0, 1, 1, 10000 },
	{ "bond-reuse", "SimPeer", 1, 0, 1, 0, 0, 0, 0, 0, 0, 0 },
	{ "both-central", "BothRoles", 1, 0, 0, 0, 1, 8000, 0, 0, 0, 0 },
};

static const struct Mode *mode;

static struct bt_uuid_128 serviceUuid = BT_UUID_INIT_128(
	0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0, 0x93, 0xf3, 0xa3, 0xb5, 0x01, 0x00, 0x40, 0x6e);
static struct bt_uuid_16 valueUuid = BT_UUID_INIT_16(0x2a6f);

static const struct bt_le_scan_param scanParam = {
	.type = BT_LE_SCAN_TYPE_ACTIVE,
	.options = BT_LE_SCAN_OPT_FILTER_DUPLICATE,
	.interval = 0x0060,
	.window = 0x0030,
};

K_SEM_DEFINE(scannedSem, 0, 1);
K_SEM_DEFINE(connectedSem, 0, 1);
K_SEM_DEFINE(disconnectedSem, 0, 1);
K_SEM_DEFINE(stepSem, 0, 1);
K_SEM_DEFINE(securitySem, 0, 1);
K_SEM_DEFINE(notifySem, 0, 1);

static bt_addr_le_t peerAddress;
static bool scanFound;
static struct bt_conn *link;
static int connectError;
static struct bt_gatt_discover_params discover;
static struct bt_gatt_subscribe_params subscription;
static uint16_t serviceEnd;
static uint16_t serviceStart;
static bool serviceFound;
static uint16_t valueHandle;
static uint16_t cccHandle;
static int subscribeError;

// The counts of the run. Each one is compared with the mode when the run has ended.
static uint32_t connections;
static uint32_t disconnections;
static uint32_t securityOk;
static uint32_t securityFailures;
static uint32_t pairingsCompleted;
static uint32_t pairingsBonded;
static uint32_t subscribeBeforeRefused;
static uint32_t subscribeAfterOk;
static uint32_t notifyBeforeSecurity;
static uint32_t notifyTotal;
static uint32_t lostLinks;
static uint32_t roundsDone;
static uint32_t subscribeRoundsOk;
static uint32_t plainTotalB;
static uint32_t plainTotalC;
static bool securityArmed;

// The subscription mode: two plain notify characteristics, subscribed one right after the other.
static struct bt_uuid_16 plainBUuid = BT_UUID_INIT_16(0x2a70);
static struct bt_uuid_16 plainCUuid = BT_UUID_INIT_16(0x2a74);
static struct bt_gatt_subscribe_params plainSubscriptions[2];
static int plainCounts[2];
K_SEM_DEFINE(plainSem, 0, 1);
static int notifyCount;


static void scanReport(const bt_addr_le_t *addr, int8_t rssi, uint8_t advType, struct net_buf_simple *buf) {
	ARG_UNUSED(rssi);
	ARG_UNUSED(advType);

	if (scanFound) {
		return;
	}

	struct net_buf_simple_state state;
	bool found = false;
	net_buf_simple_save(buf, &state);
	while (buf->len > 1) {
		uint8_t length = net_buf_simple_pull_u8(buf);
		if (length == 0 || length > buf->len) {
			break;
		}

		uint8_t type = net_buf_simple_pull_u8(buf);
		uint8_t valueLength = length - 1;
		if (type == BT_DATA_NAME_COMPLETE && valueLength == strlen(mode->targetName) && memcmp(buf->data, mode->targetName, valueLength) == 0) {
			found = true;
		}

		net_buf_simple_pull(buf, valueLength);
	}

	net_buf_simple_restore(buf, &state);

	if (found) {
		scanFound = true;
		bt_addr_le_copy(&peerAddress, addr);
		bt_le_scan_stop();
		k_sem_give(&scannedSem);
	}
}


// The reference to the connection is the one bt_conn_le_create() returns into link, so the callback takes none.
static void connected(struct bt_conn *conn, uint8_t err) {
	ARG_UNUSED(conn);
	connectError = err;
	if (err == 0) {
		connections++;
	}

	k_sem_give(&connectedSem);
}


static void disconnected(struct bt_conn *conn, uint8_t reason) {
	ARG_UNUSED(conn);
	printk("CENTRAL disconnected reason %u\n", reason);
	disconnections++;
	if (link != NULL) {
		bt_conn_unref(link);
		link = NULL;
	}

	k_sem_give(&disconnectedSem);
}


static void securityChanged(struct bt_conn *conn, bt_security_t level, enum bt_security_err err) {
	ARG_UNUSED(conn);
	printk("CENTRAL SECURITY level %d err %d\n", level, err);
	if (securityArmed && err == BT_SECURITY_ERR_SUCCESS && level == BT_SECURITY_L2) {
		securityOk++;
	} else {
		securityFailures++;
	}

	k_sem_give(&securitySem);
}


static struct bt_conn_cb connectionCallbacks = {
	.connected = connected,
	.disconnected = disconnected,
	.security_changed = securityChanged,
};


static void pairingComplete(struct bt_conn *conn, bool bonded) {
	ARG_UNUSED(conn);
	printk("CENTRAL pairing complete bonded %d\n", bonded ? 1 : 0);
	pairingsCompleted++;
	if (bonded) {
		pairingsBonded++;
	}
}


static struct bt_conn_auth_info_cb authInfoCallbacks = {
	.pairing_complete = pairingComplete,
};


static void passkeyEntry(struct bt_conn *conn) {
	printk("CENTRAL passkey asked, entering a wrong one\n");
	bt_conn_auth_passkey_entry(conn, 999999);
}


static void authCancel(struct bt_conn *conn) {
	ARG_UNUSED(conn);
	printk("CENTRAL pairing cancelled\n");
}


static struct bt_conn_auth_cb authCallbacks = {
	.passkey_entry = passkeyEntry,
	.cancel = authCancel,
};


static uint8_t discoverService(struct bt_conn *conn, const struct bt_gatt_attr *attr, struct bt_gatt_discover_params *params) {
	ARG_UNUSED(conn);
	ARG_UNUSED(params);

	if (attr == NULL) {
		printk("CENTRAL service not found\n");
		serviceFound = false;
		k_sem_give(&stepSem);
		return BT_GATT_ITER_STOP;
	}

	serviceFound = true;
	const struct bt_gatt_service_val *service = attr->user_data;
	serviceStart = attr->handle;
	serviceEnd = service->end_handle;
	printk("CENTRAL service handles %u to %u\n", serviceStart, serviceEnd);
	k_sem_give(&stepSem);
	return BT_GATT_ITER_STOP;
}


static uint8_t discoverCharacteristic(struct bt_conn *conn, const struct bt_gatt_attr *attr, struct bt_gatt_discover_params *params) {
	ARG_UNUSED(conn);
	ARG_UNUSED(params);

	if (attr == NULL) {
		printk("CENTRAL characteristic not found\n");
		k_sem_give(&stepSem);
		return BT_GATT_ITER_STOP;
	}

	const struct bt_gatt_chrc *chrc = attr->user_data;
	valueHandle = chrc->value_handle;
	printk("CENTRAL value handle %u properties 0x%02x\n", valueHandle, chrc->properties);
	k_sem_give(&stepSem);
	return BT_GATT_ITER_STOP;
}


static uint8_t discoverCccd(struct bt_conn *conn, const struct bt_gatt_attr *attr, struct bt_gatt_discover_params *params) {
	ARG_UNUSED(conn);
	ARG_UNUSED(params);

	if (attr == NULL) {
		printk("CENTRAL configuration not found\n");
		k_sem_give(&stepSem);
		return BT_GATT_ITER_STOP;
	}

	cccHandle = attr->handle;
	printk("CENTRAL configuration handle %u\n", cccHandle);
	k_sem_give(&stepSem);
	return BT_GATT_ITER_STOP;
}


static uint8_t notified(struct bt_conn *conn, struct bt_gatt_subscribe_params *params, const void *data, uint16_t length) {
	ARG_UNUSED(conn);
	ARG_UNUSED(params);

	if (data == NULL) {
		printk("CENTRAL unsubscribed\n");
		return BT_GATT_ITER_STOP;
	}

	notifyCount++;
	notifyTotal++;
	if (!securityArmed || securityOk == 0U) {
		notifyBeforeSecurity++;
	}

	printk("CENTRAL NOTIFY %d length %u first %u\n", notifyCount, length, ((const uint8_t *)data)[0]);
	if (notifyCount == NOTIFY_WANTED) {
		k_sem_give(&notifySem);
	}

	return BT_GATT_ITER_CONTINUE;
}


static void subscribed(struct bt_conn *conn, uint8_t err, struct bt_gatt_subscribe_params *params) {
	ARG_UNUSED(conn);
	ARG_UNUSED(params);
	printk("CENTRAL SUBSCRIBE result %u\n", err);
	subscribeError = err;
	k_sem_give(&stepSem);
}


static bool waitFor(struct k_sem *sem, k_timeout_t timeout, const char *what) {
	if (k_sem_take(sem, timeout) != 0) {
		printk("CENTRAL TIMEOUT %s\n", what);
		return false;
	}

	return true;
}


static uint8_t plainNotified(struct bt_conn *conn, struct bt_gatt_subscribe_params *params, const void *data, uint16_t length) {
	ARG_UNUSED(conn);

	if (data == NULL) {
		return BT_GATT_ITER_STOP;
	}

	int index = (params == &plainSubscriptions[0]) ? 0 : 1;
	plainCounts[index]++;
	if (index == 0) {
		plainTotalB++;
	} else {
		plainTotalC++;
	}

	printk("CENTRAL PLAIN NOTIFY %s value %u length %u first %u\n", index == 0 ? "B" : "C", params->value_handle, length,
	       ((const uint8_t *)data)[0]);
	if (plainCounts[0] >= 1 && plainCounts[1] >= 1) {
		k_sem_give(&plainSem);
	}

	return BT_GATT_ITER_CONTINUE;
}


// Discovers the characteristic with the UUID in the service, and its configuration. The callbacks store the handles in valueHandle and cccHandle.
static bool discoverCharacteristicAt(const struct bt_uuid *uuid) {
	discover.uuid = uuid;
	discover.func = discoverCharacteristic;
	discover.start_handle = serviceStart;
	discover.end_handle = serviceEnd;
	discover.type = BT_GATT_DISCOVER_CHARACTERISTIC;
	if (bt_gatt_discover(link, &discover) != 0 || !waitFor(&stepSem, K_SECONDS(30), "characteristic")) {
		return false;
	}

	discover.uuid = BT_UUID_GATT_CCC;
	discover.func = discoverCccd;
	discover.start_handle = valueHandle + 1;
	discover.end_handle = serviceEnd;
	discover.type = BT_GATT_DISCOVER_DESCRIPTOR;
	return bt_gatt_discover(link, &discover) == 0 && waitFor(&stepSem, K_SECONDS(30), "configuration");
}


static bool discoverAll(void);


// One connection: both plain characteristics are subscribed one right after the other, and each must deliver the value its peer sent from
// inside onSubscribe.
static void runSubscribeRound(void) {
	const struct bt_uuid *uuids[2] = { &plainBUuid.uuid, &plainCUuid.uuid };

	if (!discoverAll()) {
		return;
	}

	for (int i = 0; i < 2; i++) {
		if (!discoverCharacteristicAt(uuids[i])) {
			printk("CENTRAL discovery %d failed\n", i);
			return;
		}

		memset(&plainSubscriptions[i], 0, sizeof(plainSubscriptions[i]));
		plainSubscriptions[i].notify = plainNotified;
		plainSubscriptions[i].subscribe = subscribed;
		plainSubscriptions[i].value_handle = valueHandle;
		plainSubscriptions[i].ccc_handle = cccHandle;
		plainSubscriptions[i].value = BT_GATT_CCC_NOTIFY;
		plainCounts[i] = 0;
	}

	// No wait between the two writes.
	int errB = bt_gatt_subscribe(link, &plainSubscriptions[0]);
	int errC = bt_gatt_subscribe(link, &plainSubscriptions[1]);
	printk("CENTRAL subscribe start B %d C %d\n", errB, errC);
	if (waitFor(&stepSem, K_SECONDS(30), "subscribe result") && waitFor(&stepSem, K_SECONDS(30), "subscribe result")) {
		if (errB == 0 && errC == 0 && waitFor(&plainSem, K_SECONDS(60), "plain notifications")) {
			subscribeRoundsOk++;
		}
	}

	printk("CENTRAL SUBSCRIBE ROUND counts B %d C %d\n", plainCounts[0], plainCounts[1]);
}


static bool discoverAll(void) {
	if (link == NULL) {
		return false;
	}

	discover.uuid = &serviceUuid.uuid;
	discover.func = discoverService;
	discover.start_handle = BT_ATT_FIRST_ATTRIBUTE_HANDLE;
	discover.end_handle = BT_ATT_LAST_ATTRIBUTE_HANDLE;
	discover.type = BT_GATT_DISCOVER_PRIMARY;
	serviceFound = false;
	if (bt_gatt_discover(link, &discover) != 0 || !waitFor(&stepSem, K_SECONDS(30), "service") || !serviceFound || link == NULL) {
		return false;
	}

	discover.uuid = &valueUuid.uuid;
	discover.func = discoverCharacteristic;
	discover.start_handle = serviceStart;
	discover.end_handle = serviceEnd;
	discover.type = BT_GATT_DISCOVER_CHARACTERISTIC;
	if (bt_gatt_discover(link, &discover) != 0 || !waitFor(&stepSem, K_SECONDS(30), "characteristic") || link == NULL) {
		return false;
	}

	discover.uuid = BT_UUID_GATT_CCC;
	discover.func = discoverCccd;
	discover.start_handle = valueHandle + 1;
	discover.end_handle = serviceEnd;
	discover.type = BT_GATT_DISCOVER_DESCRIPTOR;
	if (bt_gatt_discover(link, &discover) != 0 || !waitFor(&stepSem, K_SECONDS(30), "configuration")) {
		return false;
	}

	return true;
}


static void subscribe(void) {
	memset(&subscription, 0, sizeof(subscription));
	subscription.notify = notified;
	subscription.subscribe = subscribed;
	subscription.value_handle = valueHandle;
	subscription.ccc_handle = cccHandle;
	subscription.value = BT_GATT_CCC_NOTIFY;
}


// One round over the link. The first round (and every one of a wrong-passkey run) discovers the encrypted characteristic, tries to subscribe over
// the open link, pairs, and subscribes again. The other rounds encrypt the link again when the mode says so.
static void runRound(int round) {
	if (mode->subscribeMode) {
		runSubscribeRound();
		return;
	}

	bool full = (round == 1) || (mode->wrongPasskey != 0);

	if (link == NULL) {
		return;
	}

	if (!full) {
		if (mode->reencrypt) {
			securityArmed = true;
			int secErr = bt_conn_set_security(link, BT_SECURITY_L2);
			printk("CENTRAL set_security L2 round %d start %d\n", round, secErr);
			if (secErr == 0) {
				waitFor(&securitySem, K_SECONDS(60), "security of a later round");
			}
		}

		return;
	}

	if (!discoverAll() || link == NULL) {
		return;
	}

	subscribe();
	int err = bt_gatt_subscribe(link, &subscription);
	printk("CENTRAL subscribe before pairing start %d\n", err);
	if (err == 0) {
		waitFor(&stepSem, K_SECONDS(30), "subscribe before pairing");
	}

	// The first subscription needs the encrypted link, so the peer refuses it with an ATT error.
	if (subscribeError != 0) {
		subscribeBeforeRefused++;
	}

	securityArmed = true;
	err = bt_conn_set_security(link, BT_SECURITY_L2);
	printk("CENTRAL set_security L2 start %d\n", err);

	// When the peer has asked for the encryption already, the stack encrypts with the stored key, and the security change is awaited.
	if (err == -EBUSY) {
		err = 0;
	}

	if (err != 0) {
		return;
	}

	if (!waitFor(&securitySem, K_SECONDS(60), "security")) {
		return;
	}

	if (mode->wrongPasskey) {
		return;
	}

	subscribe();
	err = bt_gatt_subscribe(link, &subscription);
	printk("CENTRAL subscribe after pairing start %d\n", err);
	if (err == 0) {
		waitFor(&stepSem, K_SECONDS(30), "subscribe after pairing");
	}

	if (subscribeError == 0) {
		subscribeAfterOk++;
		waitFor(&notifySem, K_SECONDS(60), "notifications");
	}
}


// Checks the counts of the run against the mode. Each count is exact.
static bool checkRun(void) {
	bool ok = true;
	uint32_t rounds = mode->rounds;

	if (mode->connectOnly) {
		ok = connections == 1U && disconnections == 1U && roundsDone == 1U;
	} else if (mode->subscribeMode) {
		ok = ok && plainTotalB == rounds && plainTotalC == rounds && subscribeRoundsOk == rounds;
		ok = ok && connections == rounds + mode->expectedLostLinks && disconnections == connections;
		ok = ok && securityOk == 0U && securityFailures == 0U;
	} else if (mode->wrongPasskey) {
		ok = ok && connections == 1U && disconnections == 1U && securityOk == 0U && securityFailures == 1U;
		ok = ok && subscribeBeforeRefused == 1U && pairingsCompleted == 0U;
	} else {
		ok = ok && connections == rounds + mode->expectedLostLinks && disconnections == connections;
		ok = ok && lostLinks == mode->expectedLostLinks;
		ok = ok && securityOk == rounds && securityFailures == 0U;
		ok = ok && pairingsCompleted == mode->expectedPairings;
		ok = ok && pairingsBonded == mode->expectedBonds;
		ok = ok && subscribeBeforeRefused == 1U && subscribeAfterOk == 1U;
		ok = ok && notifyTotal >= NOTIFY_WANTED && notifyBeforeSecurity == 0U;
	}

	if (!ok) {
		printk("CENTRAL counts: connections %u disconnections %u lost %u security %u failures %u pairings %u subscribe refused %u ok %u "
		       "notify %u early %u, rounds %u\n",
		       connections, disconnections, lostLinks, securityOk, securityFailures, pairingsCompleted, subscribeBeforeRefused,
		       subscribeAfterOk, notifyTotal, notifyBeforeSecurity, rounds);
	}

	return ok;
}


static void runMode(void) {
	int err = bt_enable(NULL);
	printk("CENTRAL bt_enable %d\n", err);

	// With the settings, the host is ready only after they are loaded, so the bonds of an earlier run are read here.
	err = settings_load();
	printk("CENTRAL settings_load %d\n", err);

	// Keep the keys of the pairing, so that a reconnect to the bonded peer finds them.
	bt_set_bondable(true);

	bt_conn_cb_register(&connectionCallbacks);
	bt_conn_auth_info_cb_register(&authInfoCallbacks);

	// A passkey callback makes the central ask for a passkey, so it is registered only for the wrong passkey.
	if (mode->wrongPasskey) {
		bt_conn_auth_cb_register(&authCallbacks);
	}

	if (mode->startDelayMs > 0) {
		k_sleep(K_MSEC(mode->startDelayMs));
	}

	// A link that is lost before its round ends (another central may take the peer's one advertising window) is counted, and the round is
	// tried again. The count is part of the check: a run with more lost links than the mode expects fails.
	for (uint32_t round = 1; round <= mode->rounds; round++) {
		// A round starts with no event of an earlier round still counted, so a wait is for its own event.
		k_sem_reset(&scannedSem);
		k_sem_reset(&connectedSem);
		k_sem_reset(&disconnectedSem);
		scanFound = false;
		err = bt_le_scan_start(&scanParam, scanReport);
		if (err != 0) {
			printk("CENTRAL scan start %d\n", err);
			return;
		}

		if (!waitFor(&scannedSem, K_SECONDS(120), "scan")) {
			return;
		}

		err = bt_conn_le_create(&peerAddress, BT_CONN_LE_CREATE_CONN, BT_LE_CONN_PARAM_DEFAULT, &link);
		if (err != 0) {
			printk("CENTRAL connect start %d\n", err);
			return;
		}

		if (!waitFor(&connectedSem, K_SECONDS(60), "connect") || connectError != 0) {
			printk("CENTRAL connect failed %d\n", connectError);
			return;
		}

		printk("CENTRAL ROUND %u connected\n", round);
		if (mode->connectOnly) {
			// The peer ends the link, so the central only waits for its Disconnected event.
			if (!waitFor(&disconnectedSem, K_SECONDS(60), "disconnect by the peer")) {
				return;
			}

			roundsDone++;
			continue;
		}

		runRound((int)round);

		if (link == NULL) {
			lostLinks++;
			printk("CENTRAL LINK LOST in round %u, lost %u\n", round, lostLinks);
			if (lostLinks > 200) {
				return;
			}

			round--;
			continue;
		}

		roundsDone++;
		err = bt_conn_disconnect(link, BT_HCI_ERR_REMOTE_USER_TERM_CONN);
		printk("CENTRAL disconnect start %d\n", err);
		if (!waitFor(&disconnectedSem, K_SECONDS(30), "disconnect")) {
			return;
		}
	}
}


static void runCentral(void) {
	TEST_START("central %s", mode->testId);
	runMode();

	printk("CENTRAL rounds %u connections %u lost %u\n", roundsDone, connections, lostLinks);
	if (roundsDone != mode->rounds || !checkRun()) {
		TEST_FAIL("central %s: the counts differ from the mode", mode->testId);
	}

	k_sleep(K_MSEC(mode->settleMs));
	TEST_PASS_AND_EXIT("central %s: %u rounds as expected", mode->testId, mode->rounds);
}


#define CENTRAL_TEST(name, index) \
	static void name(void) { \
		mode = &modes[index]; \
		runCentral(); \
	}

CENTRAL_TEST(CentralPass, 0)
CENTRAL_TEST(CentralFail, 1)
CENTRAL_TEST(CentralOrder, 2)
CENTRAL_TEST(CentralBond, 3)
CENTRAL_TEST(CentralNoBond, 4)
CENTRAL_TEST(CentralSubscribe, 5)
CENTRAL_TEST(CentralRestart, 6)
CENTRAL_TEST(CentralStop, 7)
CENTRAL_TEST(CentralTwoCentrals, 8)
CENTRAL_TEST(CentralTwoCentralsLate, 9)
CENTRAL_TEST(CentralBondStore, 10)
CENTRAL_TEST(CentralBondReuse, 11)
CENTRAL_TEST(CentralBothCentral, 12)


static const struct bst_test_instance testCentral[] = {
	{ .test_id = "pass", .test_main_f = CentralPass },
	{ .test_id = "fail", .test_main_f = CentralFail },
	{ .test_id = "order", .test_main_f = CentralOrder },
	{ .test_id = "bond", .test_main_f = CentralBond },
	{ .test_id = "nobond", .test_main_f = CentralNoBond },
	{ .test_id = "subscribe", .test_main_f = CentralSubscribe },
	{ .test_id = "restart", .test_main_f = CentralRestart },
	{ .test_id = "stop", .test_main_f = CentralStop },
	{ .test_id = "twocentrals", .test_main_f = CentralTwoCentrals },
	{ .test_id = "twocentrals-late", .test_main_f = CentralTwoCentralsLate },
	{ .test_id = "bond-store", .test_main_f = CentralBondStore },
	{ .test_id = "bond-reuse", .test_main_f = CentralBondReuse },
	{ .test_id = "both-central", .test_main_f = CentralBothCentral },
	BSTEST_END_MARKER,
};


static struct bst_test_list *InstallCentral(struct bst_test_list *tests)
{
	return bst_add_tests(tests, testCentral);
}


bst_test_install_t test_installers[] = {
	InstallCentral,
	NULL,
};


int main(void)
{
	bst_main();
	return 0;
}
