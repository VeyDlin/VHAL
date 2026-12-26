#pragma once
#include <Adapter/BleAdapter.h>
#include "Ble/BleConversions.h"
#include "Ble/BleEventQueue.h"
#include "Ble/BleGattClient.h"
#include "Ble/BleGattTable.h"
#include "Ble/BleTransmitBudget.h"
#include <Protocols/Ble/AdvertisingDataBuilder.h>
#include <cstdint>
#include <span>
#include <zephyr/kernel.h>
#include <zephyr/net_buf.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/hci_vs.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/gatt.h>

#if defined(CONFIG_BT_SETTINGS)
	#include <zephyr/settings/settings.h>
#endif


using ABle = class BleAdapterZephyr;


// Bluetooth Low Energy on the Zephyr Bluetooth host, with Zephyr's open controller. The host keeps one radio, so the application
// holds one instance. The host's callbacks carry no user argument, so they reach the adapter through a static pointer.
//
// The roles are Zephyr's own options, set by the application. A role that is off is not compiled, and its methods return notSupported:
// the peripheral role is CONFIG_BT_PERIPHERAL, the central role CONFIG_BT_CENTRAL, the observer role CONFIG_BT_OBSERVER, and the GATT client
// CONFIG_BT_GATT_CLIENT. The connection table needs CONFIG_BT_CONN, which the peripheral and the central role select.
//
// The GATT table is registered before the host starts, and it is fixed while the radio runs. The host keeps pointers to the
// Service, Characteristic and Descriptor objects, to their UUIDs and to the attribute arrays, so those objects must outlive the radio.
//
// Callbacks run in the Bluetooth receive work queue (bt_workq, hci_core.c). recycled runs in the system work queue, and the
// advertising and scan durations run there too. Do not block in a callback.
class BleAdapterZephyr : public BleAdapter {
public:
	static constexpr uint8 maxServices = CONFIG_VHAL_BLE_SERVICES;
	static constexpr uint8 maxCharacteristics = CONFIG_VHAL_BLE_CHARACTERISTICS;
	static constexpr uint8 maxDescriptors = CONFIG_VHAL_BLE_DESCRIPTORS;

	// The longest value a notification or an indication carries: the ATT attribute length limit (att.h).
	static constexpr uint16 maxValueSize = BT_ATT_MAX_ATTRIBUTE_LEN;

	// The largest ATT MTU of this build is CONFIG_BT_L2CAP_TX_MTU: the local Server Rx MTU is limited to it (att_internal.h,
	// BT_LOCAL_ATT_MTU_UATT), and the ATT MTU is the minimum of the two Rx MTUs (att.c, bt_att_mtu). A notification has 3 bytes of header.
#if defined(CONFIG_BT_PERIPHERAL)
	static constexpr uint16 maxNotifyPayload = CONFIG_BT_L2CAP_TX_MTU - 3;
	static_assert(CONFIG_BT_L2CAP_TX_MTU >= 4, "VHAL BLE: CONFIG_BT_L2CAP_TX_MTU must be at least 4 for a notification (3 bytes of header)");
#else
	static constexpr uint16 maxNotifyPayload = 0;
#endif

	// The host's connection table. Without CONFIG_BT_CONN there is no connection, and one entry keeps the array non-empty.
#if defined(CONFIG_BT_CONN)
	static constexpr uint8 maxConnections = CONFIG_BT_MAX_CONN;
	static_assert(CONFIG_BT_MAX_CONN <= 255, "VHAL BLE: a connection index has 8 bits, so CONFIG_BT_MAX_CONN must be at most 255");
#else
	static constexpr uint8 maxConnections = 1;
#endif


private:
	// The state of one connection, indexed by bt_conn_index(). The adapter holds one reference to the host's connection object from
	// connected until disconnected. disconnectPending marks the Disconnected event that recycled posts.
	struct ConnectionSlot {
		bt_conn *conn = nullptr;

		// Another one for each connection that takes the slot. It stays when the connection ends, until the next one begins.
		uint16 generation = 0;

		// Set when this device asked for the connection.
		bool central = false;
		bool disconnectPending = false;

		// The indication that waits for its confirmation, and the tag of the ATT buffer that it holds.
		bool indicationInFlight = false;
		void *indicationTag = nullptr;

		// The MtuChanged of a connection that the host reports before its Connected: it is posted after the Connected.
		bool mtuPending = false;

		// A pairing that security_changed reported with an error, until its pairing_failed call or the end of the connection. The reason
		// is the bt_security_err of that call (conn.h), as a number. Reset by a connection that begins or ends, and by Stop().
		bool failureReported = false;
		uint8 failureReason = 0;
	};


	using EventQueue = BleEventQueue<maxConnections, maxCharacteristics>;
	using QueueEntry = EventQueue::Entry;


	// The bt_data structures of one advertising PDU. The bytes they point to are in the same payload, so a payload is never copied.
	struct AdvertisingPayload {
		static constexpr uint8 maxStructures = BleAdapter::maxLegacyDataSize / 2;

		uint8 advertisingBytes[BleAdapter::maxLegacyDataSize] = {};
		uint8 advertisingSize = 0;
		uint8 responseBytes[BleAdapter::maxLegacyDataSize] = {};
		uint8 responseSize = 0;
		bt_data advertising[maxStructures] = {};
		uint8 advertisingCount = 0;
		bt_data response[maxStructures] = {};
		uint8 responseCount = 0;
	};


	ConnectionSlot connections[maxConnections] = {};

	// The callback structures are static: the host keeps them after an adapter is destroyed, and it has no unregister call for the GATT
	// one (gatt.h). They are registered once for the program, and the static instance decides whether a callback does anything.
	static inline bt_conn_cb connectionCallbacks = {};
	static inline bt_conn_auth_cb authCallbacks = {};
	static inline bt_conn_auth_info_cb authInfoCallbacks = {};
	static inline bt_gatt_cb gattCallbacks = {};
	static inline bool callbacksRegistered = false;
	static inline bool authInfoRegistered = false;

	// The TX power the application set. It is kept, so the advertising and every connection made later get it, and it is applied again at
	// each start.
	int8 txPowerDbm = 0;
	bool txPowerSet = false;

	BleGattTable<maxServices, maxCharacteristics, maxDescriptors, maxConnections> gattTable;

	// One indication in flight per connection. The host keeps the parameters until the confirmation, so each slot has its own.
	bt_gatt_indicate_params indications[maxConnections] = {};

	// The durations of advertising and scanning run in the system work queue. timeoutThread is the thread of a duration handler while it
	// runs, so that Stop() called from a handler returns busy instead of waiting for the handler it runs in.
	k_work_delayable advertisingTimeout = {};
	k_work_delayable scanTimeout = {};
	k_tid_t timeoutThread = nullptr;

	// Written under the critical section. A handler and a stop race for the flag: whoever clears it ends the operation.
	bool advertisingRunning = false;

	// Whoever takes a running scan to stopping ends it, and a new scan starts only from idle. So a stop never touches a later scan.
	enum class ScanState : uint8 { idle, running, stopping };
	ScanState scanState = ScanState::idle;
	Callback::Function<void(const ScanResult& result)> scanCallback;

	// The events and subscription changes that wait for the application. One thread at a time raises them (Drain()). drainingThread is that
	// thread: a Stop() from one of its callbacks cannot wait for it.
	EventQueue queue;
	bool draining = false;
	k_tid_t drainingThread = nullptr;

	// Set while Stop() runs. The callbacks that it raises find the adapter stopped.
	bool stopping = false;

	// The work item is static, since the system work queue may still hold it when an adapter is destroyed. connectionRecycled tells its
	// handler that the host has freed a connection object.
	static inline k_work drainWork = {};
	static inline bool connectionRecycled = false;

	// The thread of the host's work queue, known since the first connection.
	static inline k_tid_t hostThread = nullptr;

#if defined(CONFIG_BT_CENTRAL)
	// The attempt of the central role. centralAttempt holds the reference that bt_conn_le_create() gave, from the start of the attempt
	// until its end. It is null while the attempt has not returned to Connect(), and centralEnded records an attempt that ended in that
	// time. centralBusy is set from Connect() until the attempt ends.
	bt_conn *centralAttempt = nullptr;
	bool centralBusy = false;
	bool centralEnded = false;
	bool centralCancelRequested = false;
#endif

	static inline BleAdapterZephyr *instance = nullptr;


public:
	// The advertising PDU limit of the contract, and the limits that the advertising and scan parameters are checked against.
	static constexpr uint8 maxAdvertisedUuids = 8;
	static constexpr uint16 minIntervalMs = 20;
	static constexpr uint16 maxIntervalMs = 10240;


	BleAdapterZephyr() {
#if defined(CONFIG_BT_PERIPHERAL)
		k_work_init_delayable(&advertisingTimeout, OnAdvertisingTimeout);
#endif
#if defined(CONFIG_BT_OBSERVER)
		k_work_init_delayable(&scanTimeout, OnScanTimeout);
#endif
	}


	BleAdapterZephyr(const BleAdapterZephyr&) = delete;
	BleAdapterZephyr& operator=(const BleAdapterZephyr&) = delete;


	// The host's callbacks hold this adapter, so an initialized one is torn down before the instance is cleared.
	~BleAdapterZephyr() {
		if (peripheryState == PeripheryState::initialized) {
			Deinitialization();
		}

		if (instance == this) {
			instance = nullptr;
		}
	}


	// Queues one notification to every subscribed peer, as a notification or an indication by the peer's subscription. The value is copied
	// once, so every peer gets the same bytes. Notify never blocks: a peer that has no buffer left in the host's pool returns outOfMemory
	// because the host would wait for a free buffer without a limit (att.c, bt_att_chan_create_pdu). The first failure is returned, and the
	// other peers are still tried.
	ResultStatus Notify(Characteristic& characteristic) override {
#if defined(CONFIG_BT_PERIPHERAL)
		if (!IsRunning()) {
			return ResultStatus::noInit;
		}

		bt_gatt_attr *attribute = gattTable.FindValueAttribute(characteristic);
		if (attribute == nullptr) {
			return ResultStatus::notExist;
		}

		uint16 length = characteristic.GetLength();
		if (length > maxValueSize) {
			return ResultStatus::outOfRange;
		}

		// No link of this build can carry more than maxNotifyPayload bytes, so nothing is copied for such a value.
		if (length > maxNotifyPayload) {
			return ResultStatus::invalidParameter;
		}

		// The copy takes maxNotifyPayload bytes of the calling thread's stack.
		uint8 snapshot[maxNotifyPayload] = {};
		if (length > 0) {
			std::memcpy(snapshot, characteristic.GetValue(), length);
		}

		ResultStatus result = ResultStatus::ok;
		for (uint8 index = 0; index < maxConnections; index++) {
			bt_conn *conn = AcquireConnection(index);
			if (conn == nullptr) {
				continue;
			}

			ResultStatus status = SendToPeer(index, conn, attribute, characteristic.readSecurity, snapshot, length);
			bt_conn_unref(conn);
			if (status != ResultStatus::ok && result == ResultStatus::ok) {
				result = status;
			}
		}

		return result;
#else
		(void)characteristic;
		return ResultStatus::notSupported;
#endif
	}


	// Starts legacy advertising. durationMs ends it: the adapter then stops the advertising and raises AdvertisingStopped, in the system work
	// queue. A connection ends the advertising without an event, and so does StopAdvertising().
	ResultStatus StartAdvertising(const AdvertisingConfig& config) override {
#if defined(CONFIG_BT_PERIPHERAL)
		if (!IsRunning()) {
			return ResultStatus::noInit;
		}

		if (config.intervalMinMs < minIntervalMs || config.intervalMaxMs > maxIntervalMs || config.intervalMinMs > config.intervalMaxMs) {
			return ResultStatus::invalidParameter;
		}

		AdvertisingPayload payload;
		ResultStatus status = BuildAdvertisingPayload(config, payload);
		if (status != ResultStatus::ok) {
			return status;
		}

		bt_le_adv_param param = {};
		param.id = BT_ID_DEFAULT;
		// A scan response needs the scannable option of the legacy advertising set (bluetooth.h, BT_LE_ADV_OPT_SCANNABLE).
		param.options = config.connectable ? BT_LE_ADV_OPT_CONN : BT_LE_ADV_OPT_NONE;
		if (payload.responseCount > 0) {
			param.options |= BT_LE_ADV_OPT_SCANNABLE;
		}
		param.interval_min = MsToUnits(config.intervalMinMs);
		param.interval_max = MsToUnits(config.intervalMaxMs);

		// The flag is taken before the start. A connection that comes in during the start clears it, and then no duration is scheduled.
		// A start while one runs returns busy and leaves the running advertising and its duration alone.
		bool busyNow = false;
		System::CriticalSection(true);
		if (advertisingRunning) {
			busyNow = true;
		} else {
			advertisingRunning = true;
		}

		System::CriticalSection(false);
		if (busyNow) {
			return ResultStatus::busy;
		}

		// bt_le_adv_start() copies the structures into the advertising set (adv.c), so the payload is needed for the call only.
		int rc = bt_le_adv_start(&param, payload.advertising, payload.advertisingCount, payload.response, payload.responseCount);
		if (rc != 0) {
			System::CriticalSection(true);
			advertisingRunning = false;
			System::CriticalSection(false);
			return BleConversions::MapError(rc);
		}

#if defined(CONFIG_BT_CTLR_TX_PWR_DYNAMIC_CONTROL)
		// The advertising set takes the level of the application again, since the controller was reset when the radio stopped.
		int8 level = 0;
		bool set = false;
		System::CriticalSection(true);
		level = txPowerDbm;
		set = txPowerSet;
		System::CriticalSection(false);
		int8 selected = 0;
		if (set) {
			WriteTxPower(BT_HCI_VS_LL_HANDLE_TYPE_ADV, 0, level, selected);
		}
#endif

		// The duration is scheduled only while the advertising is still the one that was started.
		if (config.durationMs > 0) {
			bool stillRunning = false;
			System::CriticalSection(true);
			stillRunning = advertisingRunning;
			System::CriticalSection(false);
			if (stillRunning) {
				k_work_schedule(&advertisingTimeout, K_MSEC(config.durationMs));
			}
		}

		return ResultStatus::ok;
#else
		(void)config;
		return ResultStatus::notSupported;
#endif
	}


	// Ends the advertising. ok when none runs. It raises no event: the application asked for the stop.
	ResultStatus StopAdvertising() override {
#if defined(CONFIG_BT_PERIPHERAL)
		if (!IsRunning()) {
			return ResultStatus::noInit;
		}

		System::CriticalSection(true);
		advertisingRunning = false;
		System::CriticalSection(false);
		k_work_cancel_delayable(&advertisingTimeout);
		return BleConversions::MapError(bt_le_adv_stop());
#else
		return ResultStatus::notSupported;
#endif
	}


	// Starts a scan. durationMs ends it: the adapter stops the scan and raises ScanStopped, in the system work queue. StopScan() ends it
	// without an event.
	ResultStatus StartScan(const ScanConfig& config, Callback::Function<void(const ScanResult& result)> onResult) override {
#if defined(CONFIG_BT_OBSERVER)
		if (!IsRunning()) {
			return ResultStatus::noInit;
		}

		if (onResult == nullptr) {
			return ResultStatus::invalidParameter;
		}

		if (config.intervalMs == 0 || config.windowMs == 0 || config.windowMs > config.intervalMs || config.intervalMs > maxIntervalMs) {
			return ResultStatus::invalidParameter;
		}

		bt_le_scan_param param = {};
		param.type = config.active ? BT_LE_SCAN_TYPE_ACTIVE : BT_LE_SCAN_TYPE_PASSIVE;
		param.options = config.filterDuplicates ? BT_LE_SCAN_OPT_FILTER_DUPLICATE : BT_LE_SCAN_OPT_NONE;
		param.interval = MsToUnits(config.intervalMs);
		param.window = MsToUnits(config.windowMs);

		// The callback is set before the scan starts: a report can arrive in the host's thread before bt_le_scan_start() returns.
		// The state is taken before the start, so two starts at the same time cannot both run. A start while one runs returns busy.
		System::CriticalSection(true);
		bool busyNow = scanState != ScanState::idle;
		if (!busyNow) {
			scanState = ScanState::running;
			scanCallback = onResult;
		}

		System::CriticalSection(false);
		if (busyNow) {
			return ResultStatus::busy;
		}

		int rc = bt_le_scan_start(&param, OnScanReport);
		System::CriticalSection(true);
		bool stillRunning = scanState == ScanState::running;
		if (rc != 0 && stillRunning) {
			scanState = ScanState::idle;
			scanCallback = nullptr;
		}

		System::CriticalSection(false);
		if (rc != 0) {
			// -EPERM: a connect attempt runs, and the controller does not scan beside it (scan.c, scan_check_if_state_allowed).
			return rc == -EPERM ? ResultStatus::busy : BleConversions::MapError(rc);
		}

		// Another thread has stopped the scan during the start. The host may have started it after that stop, so it is stopped again.
		if (!stillRunning) {
			bt_le_scan_stop();
			return ResultStatus::ok;
		}

		if (config.durationMs > 0) {
			k_work_schedule(&scanTimeout, K_MSEC(config.durationMs));
		}

		return ResultStatus::ok;
#else
		(void)config;
		(void)onResult;
		return ResultStatus::notSupported;
#endif
	}


	// Ends the scan. ok when none runs. It raises no event: the application asked for the stop.
	ResultStatus StopScan() override {
#if defined(CONFIG_BT_OBSERVER)
		if (!IsRunning()) {
			return ResultStatus::noInit;
		}

		k_work_cancel_delayable(&scanTimeout);
		int rc = 0;
		EndScan(rc);
		return BleConversions::MapError(rc);
#else
		return ResultStatus::notSupported;
#endif
	}


#if defined(CONFIG_BT_CENTRAL)
	// The central role. The attempt uses the connection object that bt_conn_le_create() creates. The host returns before the attempt
	// ends, so the event may come first (see EndCentralAttempt()). The timeout is rounded up to the 10 ms units of the host.
	ResultStatus Connect(const Address& peer, const ConnectConfig& config) override {
		if (!IsRunning()) {
			return ResultStatus::noInit;
		}

		if (config.timeoutMs == 0 || config.timeoutMs > maxConnectTimeoutMs) {
			return ResultStatus::invalidParameter;
		}

		System::CriticalSection(true);
		bool busy = centralBusy;
		if (!busy) {
			centralBusy = true;
			centralEnded = false;
			centralCancelRequested = false;
		}

		System::CriticalSection(false);
		if (busy) {
			return ResultStatus::busy;
		}

		bt_addr_le_t address = BleConversions::ToBtAddress(peer);
		bt_conn_le_create_param createParam = {};
		createParam.options = BT_CONN_LE_OPT_NONE;
		createParam.interval = BT_GAP_SCAN_FAST_INTERVAL;
		createParam.window = BT_GAP_SCAN_FAST_INTERVAL;

		// A timeout of zero would select the host's default (conn.c, create_param_setup), so the rounded value is at least one unit.
		createParam.timeout = static_cast<uint16>((config.timeoutMs + 9U) / 10U);

		bt_conn *created = nullptr;
		int rc = bt_conn_le_create(&address, &createParam, BT_LE_CONN_PARAM_DEFAULT, &created);
		if (rc != 0) {
			System::CriticalSection(true);
			centralBusy = false;
			System::CriticalSection(false);
			return BleConversions::MapError(rc);
		}

		// The reference that bt_conn_le_create() gave is kept until the attempt ends. An attempt that has already ended is released here.
		// A cancel that came before the reference was known is applied now.
		bt_conn *cancelReference = nullptr;
		System::CriticalSection(true);
		bool ended = centralEnded;
		if (!ended) {
			centralAttempt = created;
			if (centralCancelRequested) {
				cancelReference = bt_conn_ref(created);
			}
		}

		System::CriticalSection(false);
		if (ended) {
			bt_conn_unref(created);
		} else if (cancelReference != nullptr) {
			bt_conn_disconnect(cancelReference, BT_HCI_ERR_LOCALHOST_TERM_CONN);
			bt_conn_unref(cancelReference);
		}

		return ResultStatus::ok;
	}


	// Ends the attempt that runs. Its end is ConnectCancelled, since the host reports a cancel and a timeout the same way (see
	// EndCentralAttempt()). ok when none runs, and when the attempt has ended by the time the cancel reaches the host.
	ResultStatus CancelConnect() override {
		if (!IsRunning()) {
			return ResultStatus::noInit;
		}

		bt_conn *reference = nullptr;
		System::CriticalSection(true);
		if (centralBusy) {
			centralCancelRequested = true;
			if (centralAttempt != nullptr) {
				reference = bt_conn_ref(centralAttempt);
			}
		}

		System::CriticalSection(false);
		if (reference == nullptr) {
			return ResultStatus::ok;
		}

		int rc = bt_conn_disconnect(reference, BT_HCI_ERR_LOCALHOST_TERM_CONN);
		bt_conn_unref(reference);
		if (rc == -ENOTCONN) {
			return ResultStatus::ok;
		}

		return BleConversions::MapError(rc);
	}
#endif


#if defined(CONFIG_BT_GATT_CLIENT)
	// GATT client. Each method holds the connection object for the call and gives it back once the host has the request. The
	// connection object stays alive until the host has completed the requests of the connection (see BleGattClient).
	ResultStatus DiscoverServices(ConnectionHandle connection, std::span<RemoteService> services, CountCallback onComplete) override {
		if (!IsRunning()) {
			return ResultStatus::noInit;
		}

		bt_conn *conn = AcquireConnection(connection);
		ResultStatus status = BleGattClient::DiscoverServices(conn, connection, services, onComplete);
		ReleaseConnection(conn);
		return status;
	}


	ResultStatus DiscoverService(ConnectionHandle connection, const Uuid& uuid, std::span<RemoteService> services, CountCallback onComplete) override {
		if (!IsRunning()) {
			return ResultStatus::noInit;
		}

		bt_conn *conn = AcquireConnection(connection);
		ResultStatus status = BleGattClient::DiscoverService(conn, connection, uuid, services, onComplete);
		ReleaseConnection(conn);
		return status;
	}


	ResultStatus DiscoverCharacteristics(ConnectionHandle connection, const RemoteService& service, std::span<RemoteCharacteristic> characteristics, CountCallback onComplete) override {
		if (!IsRunning()) {
			return ResultStatus::noInit;
		}

		bt_conn *conn = AcquireConnection(connection);
		ResultStatus status = BleGattClient::DiscoverCharacteristics(conn, connection, service, characteristics, onComplete);
		ReleaseConnection(conn);
		return status;
	}


	ResultStatus DiscoverDescriptors(ConnectionHandle connection, RemoteCharacteristic& characteristic, std::span<RemoteDescriptor> descriptors, CountCallback onComplete) override {
		if (!IsRunning()) {
			return ResultStatus::noInit;
		}

		bt_conn *conn = AcquireConnection(connection);
		ResultStatus status = BleGattClient::DiscoverDescriptors(conn, connection, characteristic, descriptors, onComplete);
		ReleaseConnection(conn);
		return status;
	}


	ResultStatus ReadCharacteristic(ConnectionHandle connection, const RemoteCharacteristic& characteristic, std::span<uint8> buffer, CountCallback onComplete) override {
		if (!IsRunning()) {
			return ResultStatus::noInit;
		}

		bt_conn *conn = AcquireConnection(connection);
		ResultStatus status = BleGattClient::ReadCharacteristic(conn, connection, characteristic, buffer, onComplete);
		ReleaseConnection(conn);
		return status;
	}


	ResultStatus WriteCharacteristic(ConnectionHandle connection, const RemoteCharacteristic& characteristic, std::span<const uint8> value, CompletionCallback onComplete) override {
		if (!IsRunning()) {
			return ResultStatus::noInit;
		}

		bt_conn *conn = AcquireConnection(connection);
		ResultStatus status = BleGattClient::WriteCharacteristic(conn, connection, characteristic, value, onComplete);
		ReleaseConnection(conn);
		return status;
	}


	ResultStatus WriteCharacteristicWithoutResponse(ConnectionHandle connection, const RemoteCharacteristic& characteristic, std::span<const uint8> value) override {
		if (!IsRunning()) {
			return ResultStatus::noInit;
		}

		bt_conn *conn = AcquireConnection(connection);
		ResultStatus status = BleGattClient::WriteCharacteristicWithoutResponse(conn, connection, characteristic, value);
		ReleaseConnection(conn);
		return status;
	}


	ResultStatus Subscribe(ConnectionHandle connection, RemoteCharacteristic& characteristic, bool indicate, CompletionCallback onComplete) override {
		if (!IsRunning()) {
			return ResultStatus::noInit;
		}

		bt_conn *conn = AcquireConnection(connection);
		ResultStatus status = BleGattClient::Subscribe(conn, connection, characteristic, indicate, onComplete);
		ReleaseConnection(conn);
		return status;
	}


	ResultStatus Unsubscribe(ConnectionHandle connection, RemoteCharacteristic& characteristic, CompletionCallback onComplete) override {
		if (!IsRunning()) {
			return ResultStatus::noInit;
		}

		bt_conn *conn = AcquireConnection(connection);
		ResultStatus status = BleGattClient::Unsubscribe(conn, connection, characteristic, onComplete);
		ReleaseConnection(conn);
		return status;
	}
#endif


	// Turns the radio off. The advertising, the scan and a connect attempt end, the connections end, and the services are taken out of the
	// host. The operations of the GATT client complete with noConnection. The events of all this are raised before Stop() returns, and no
	// callback runs after it. From another thread, Stop() waits for the callback that runs. From a callback, it raises the rest itself, inside
	// that callback. The callbacks that Stop() raises find the adapter stopped, so a call from them returns noInit. The adapter can be
	// started again with SetParameters().
	//
	// busy when called from a duration handler, since the handler is the thread that Stop() would wait for, and while another Stop() runs.
	// bt_disable() itself may be called from a host callback: the host supports it (hci_core.c, bt_disable(), bt_is_work_thread()).
	ResultStatus Stop() override {
		if (timeoutThread == k_current_get()) {
			return ResultStatus::busy;
		}

		if (!started) {
			return ResultStatus::ok;
		}

		System::CriticalSection(true);
		bool busyNow = stopping;
		stopping = true;
		System::CriticalSection(false);
		if (busyNow) {
			return ResultStatus::busy;
		}

		// The durations are cancelled and a running handler is waited for. Its thread is not this one, as checked above.
		struct k_work_sync advertisingSync = {};
		struct k_work_sync scanSync = {};
		k_work_cancel_delayable_sync(&advertisingTimeout, &advertisingSync);
		k_work_cancel_delayable_sync(&scanTimeout, &scanSync);

#if defined(CONFIG_BT_CENTRAL)
		// The host may report the end of the attempt from bt_disable(). It is the end that the application asked for.
		System::CriticalSection(true);
		bool cancelRequested = centralCancelRequested;
		centralCancelRequested = true;
		System::CriticalSection(false);
#endif

		int rc = bt_disable();
		if (rc != 0) {
			// The radio still runs, with what ran before.
#if defined(CONFIG_BT_CENTRAL)
			centralCancelRequested = cancelRequested;
#endif
			stopping = false;
			return BleConversions::MapError(rc);
		}

		System::CriticalSection(true);
		advertisingRunning = false;
		scanState = ScanState::idle;
		scanCallback = nullptr;
		System::CriticalSection(false);

		UnregisterGattTable();
#if defined(CONFIG_BT_SMP)
		bt_conn_auth_cb_register(nullptr);
#endif

#if defined(CONFIG_BT_CENTRAL)
		AbandonCentralAttempt();
#endif

#if defined(CONFIG_BT_CONN)
		EndConnections();
#endif

		PostPendingDisconnects();
		DrainUntilEmpty();

		started = false;
		stopping = false;
		instance = nullptr;
		CancelDrainWork();
		return ResultStatus::ok;
	}


	// Turns the radio off with Stop(), then leaves the adapter deinitialized: every operation returns noInit until SetParameters().
	ResultStatus Deinitialization() override {
		ResultStatus status = BeforeDeinitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		status = Stop();
		if (status != ResultStatus::ok) {
			return status;
		}

		peripheryState = PeripheryState::deinitialized;
		return AfterDeinitialization();
	}


	ResultStatus Disconnect(ConnectionHandle connection) override {
#if defined(CONFIG_BT_CONN)
		if (!IsRunning()) {
			return ResultStatus::noInit;
		}

		bt_conn *conn = AcquireConnection(connection);
		if (conn == nullptr) {
			return ResultStatus::noConnection;
		}

		// The reason is the one of the contract: the user terminated the connection (hci_types.h).
		int rc = bt_conn_disconnect(conn, BT_HCI_ERR_REMOTE_USER_TERM_CONN);
		bt_conn_unref(conn);
		return BleConversions::MapError(rc);
#else
		(void)connection;
		return ResultStatus::notSupported;
#endif
	}


	// The RSSI of a connection, read from the controller (BT_HCI_OP_READ_RSSI, as in samples/bluetooth/hci_pwr_ctrl). The HCI handle comes
	// from bt_hci_get_conn_handle() (hci.h). The command can be sent from any thread: the command-complete event is routed in the caller's
	// context, not in the Bluetooth work queue (hci_core.c, bt_recv_unsafe(), BT_HCI_EVT_FLAG_RECV_PRIO at lines 3481-3486, 4819-4820).
	Result<int8> GetRssi(ConnectionHandle connection) override {
#if defined(CONFIG_BT_CONN) && defined(CONFIG_BT_CTLR_CONN_RSSI)
		if (!IsRunning()) {
			return ResultStatus::noInit;
		}

		bt_conn *conn = AcquireConnection(connection);
		if (conn == nullptr) {
			return ResultStatus::noConnection;
		}

		uint16 handle = 0;
		int rc = bt_hci_get_conn_handle(conn, &handle);
		bt_conn_unref(conn);
		if (rc != 0) {
			return BleConversions::MapError(rc);
		}

		net_buf *buf = bt_hci_cmd_alloc(K_FOREVER);
		if (buf == nullptr) {
			return ResultStatus::outOfMemory;
		}

		bt_hci_cp_read_rssi *request = reinterpret_cast<bt_hci_cp_read_rssi *>(net_buf_add(buf, sizeof(bt_hci_cp_read_rssi)));
		request->handle = sys_cpu_to_le16(handle);

		net_buf *response = nullptr;
		rc = bt_hci_cmd_send_sync(BT_HCI_OP_READ_RSSI, buf, &response);
		if (rc != 0) {
			return BleConversions::MapError(rc);
		}

		const bt_hci_rp_read_rssi *answer = reinterpret_cast<const bt_hci_rp_read_rssi *>(response->data);
		uint8 status = answer->status;
		int8 rssi = answer->rssi;
		net_buf_unref(response);

		if (status != 0) {
			return ResultStatus::error;
		}

		return rssi;
#else
		(void)connection;
		return ResultStatus::notSupported;
#endif
	}


	Result<uint16> GetMtu(ConnectionHandle connection) override {
#if defined(CONFIG_BT_CONN)
		if (!IsRunning()) {
			return ResultStatus::noInit;
		}

		bt_conn *conn = AcquireConnection(connection);
		if (conn == nullptr) {
			return ResultStatus::noConnection;
		}

		uint16 mtu = bt_gatt_get_mtu(conn);
		bt_conn_unref(conn);
		if (mtu == 0) {
			return ResultStatus::noConnection;
		}

		return mtu;
#else
		(void)connection;
		return ResultStatus::notSupported;
#endif
	}


	// The identity address of the device (bt_id_get, bluetooth.h).
	Result<Address> GetAddress() override {
		if (!IsRunning()) {
			return ResultStatus::noInit;
		}

		bt_addr_le_t addresses[1] = {};
		size_t count = 1;
		bt_id_get(addresses, &count);
		if (count == 0) {
			return ResultStatus::error;
		}

		return BleConversions::ToAddress(addresses[0]);
	}


	// The identity address of the peer (bt_conn_get_dst, conn.h). It is the identity address also for a peer that uses a private address.
	Result<Address> GetPeerAddress(ConnectionHandle connection) override {
#if defined(CONFIG_BT_CONN)
		if (!IsRunning()) {
			return ResultStatus::noInit;
		}

		bt_conn *conn = AcquireConnection(connection);
		if (conn == nullptr) {
			return ResultStatus::noConnection;
		}

		Address result = BleConversions::ToAddress(*bt_conn_get_dst(conn));
		bt_conn_unref(conn);
		return result;
#else
		(void)connection;
		return ResultStatus::notSupported;
#endif
	}


	// The security of the link, from the host's level (bt_conn_get_security). Without BT_SMP a link is always Open.
	Result<Security> GetSecurity(ConnectionHandle connection) override {
#if defined(CONFIG_BT_CONN)
		if (!IsRunning()) {
			return ResultStatus::noInit;
		}

		bt_conn *conn = AcquireConnection(connection);
		if (conn == nullptr) {
			return ResultStatus::noConnection;
		}

		Security result = SecurityOfLevel(bt_conn_get_security(conn));
		bt_conn_unref(conn);
		return result;
#else
		(void)connection;
		return ResultStatus::notSupported;
#endif
	}


	// Sets the transmit power of the advertising and of every open connection, with the controller's vendor command (as in
	// samples/bluetooth/hci_pwr_ctrl). The controller takes the largest level that does not exceed the request (ll_tx_pwr.c,
	// ll_tx_pwr_lvl_set, lll_radio_tx_pwr_floor). A request below its lowest level comes back above the request, so that is outOfRange. The
	// controller then keeps its lowest level for the advertising, and the stored value is not changed. The value is kept for the
	// connections that begin later.
	ResultStatus SetTxPower(int8 dBm) override {
#if defined(CONFIG_BT_CONN) && defined(CONFIG_BT_CTLR_TX_PWR_DYNAMIC_CONTROL)
		if (!IsRunning()) {
			return ResultStatus::noInit;
		}

		int8 selected = 0;
		ResultStatus status = WriteTxPower(BT_HCI_VS_LL_HANDLE_TYPE_ADV, 0, dBm, selected);
		if (status != ResultStatus::ok) {
			return status;
		}

		if (selected > dBm) {
			return ResultStatus::outOfRange;
		}

		for (uint8 index = 0; index < maxConnections; index++) {
			bt_conn *conn = AcquireConnection(index);
			if (conn == nullptr) {
				continue;
			}

			uint16 handle = 0;
			int rc = bt_hci_get_conn_handle(conn, &handle);
			bt_conn_unref(conn);
			if (rc != 0) {
				return BleConversions::MapError(rc);
			}

			status = WriteTxPower(BT_HCI_VS_LL_HANDLE_TYPE_CONN, handle, dBm, selected);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		System::CriticalSection(true);
		txPowerDbm = dBm;
		txPowerSet = true;
		System::CriticalSection(false);
		return ResultStatus::ok;
#else
		(void)dBm;
		return ResultStatus::notSupported;
#endif
	}


protected:
	ResultStatus Initialization() override {
		ResultStatus status = BeforeInitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		// The host has one radio, so another adapter that is started owns the callbacks.
		if (instance != nullptr && instance != this) {
			return ResultStatus::busy;
		}

		// The table is built and registered before the host starts, since the host refuses a service after the start and before the
		// settings are loaded (gatt.c, bt_gatt_service_register). Build() touches only memory.
		status = CheckSecurityParameters();
		if (status != ResultStatus::ok) {
			return status;
		}

		status = BuildGattTable();
		if (status != ResultStatus::ok) {
			return status;
		}

		connectionRecycled = false;
		instance = this;
		RegisterCallbacks();

		status = RegisterGattTable();
		if (status != ResultStatus::ok) {
			instance = nullptr;
			return status;
		}

		// bt_enable(nullptr) waits until the host and the controller are ready, so SetParameters() is called from a thread.
		int rc = bt_enable(nullptr);
		if (rc != 0) {
			ReleaseRadio();
			return BleConversions::MapError(rc);
		}

#if defined(CONFIG_BT_SETTINGS)
		rc = settings_load();
		if (rc != 0) {
			ReleaseRadio();
			return BleConversions::MapError(rc);
		}
#endif

		if (parameters.deviceName != nullptr) {
			rc = bt_set_name(parameters.deviceName);
			if (rc != 0) {
				ReleaseRadio();
				return BleConversions::MapError(rc);
			}
		}

		rc = bt_set_appearance(parameters.appearance);
		if (rc != 0) {
			ReleaseRadio();
			return BleConversions::MapError(rc);
		}

#if defined(CONFIG_BT_SMP)
		status = ApplySecurity();
		if (status != ResultStatus::ok) {
			ReleaseRadio();
			return status;
		}
#endif

		started = true;
		return AfterInitialization();
	}


private:
	bool IsRunning() const {
		return peripheryState != PeripheryState::deinitialized && started && !stopping;
	}


	// Turns the host off and takes the table out again. Used when a start fails after the table is registered.
	void ReleaseRadio() {
		bt_disable();
		UnregisterGattTable();
#if defined(CONFIG_BT_SMP)
		bt_conn_auth_cb_register(nullptr);
#endif
		instance = nullptr;
	}


	// Checks the security parameters against what this build can do. Without BT_SMP there is no pairing, so bonding, MITM protection and a
	// characteristic or descriptor with security are refused. With BT_SMP only the I/O capabilities None and DisplayOnly are served: the
	// contract has no way to enter or confirm a number. The host requests MITM protection per link, from the link's required security
	// level, unless CONFIG_BT_SMP_ENFORCE_MITM makes it always (smp.c, the auth requirement). So mitm needs that option.
	// secureConnections is accepted and does not change the build: Zephyr chooses Secure Connections at build time.
	ResultStatus CheckSecurityParameters() {
#if defined(CONFIG_BT_SMP)
		if (parameters.ioCapability != IoCapability::None && parameters.ioCapability != IoCapability::DisplayOnly) {
			return ResultStatus::notSupported;
		}

		if (parameters.mitm && !IS_ENABLED(CONFIG_BT_SMP_ENFORCE_MITM)) {
			return ResultStatus::notSupported;
		}

		return ResultStatus::ok;
#else
		if (parameters.bonding || parameters.mitm || UsesSecurity()) {
			return ResultStatus::notSupported;
		}

		return ResultStatus::ok;
#endif
	}


	// True when a characteristic or a descriptor of the list asks for a security level.
	bool UsesSecurity() const {
		for (Service *service = services; service != nullptr; service = service->next) {
			for (Characteristic *characteristic = service->characteristics; characteristic != nullptr; characteristic = characteristic->next) {
				if (characteristic->readSecurity != Security::Open || characteristic->writeSecurity != Security::Open) {
					return true;
				}

				for (Descriptor *descriptor = characteristic->descriptors; descriptor != nullptr; descriptor = descriptor->next) {
					if (descriptor->readSecurity != Security::Open || descriptor->writeSecurity != Security::Open) {
						return true;
					}
				}
			}
		}

		return false;
	}


#if defined(CONFIG_BT_SMP)
	// The I/O capability is the one of the registered auth callbacks (smp.c, get_io_capa): a passkey display makes DisplayOnly, and no
	// callbacks make NoInputNoOutput. The callbacks are replaced at each start, since the host keeps one registration.
	ResultStatus ApplySecurity() {
		if (!authInfoRegistered) {
			authInfoCallbacks.pairing_failed = OnPairingFailed;
			int infoRc = bt_conn_auth_info_cb_register(&authInfoCallbacks);
			if (infoRc != 0) {
				return BleConversions::MapError(infoRc);
			}

			authInfoRegistered = true;
		}

		bt_conn_auth_cb_register(nullptr);

		if (parameters.ioCapability == IoCapability::DisplayOnly) {
			authCallbacks.passkey_display = OnPasskeyDisplay;
			authCallbacks.cancel = OnPairingCancelled;
			int rc = bt_conn_auth_cb_register(&authCallbacks);
			if (rc != 0) {
				return BleConversions::MapError(rc);
			}
		}

		bt_set_bondable(parameters.bonding);
		return ResultStatus::ok;
	}
#endif


	// Sends the value to one peer. A peer that is not subscribed, or whose link is not encrypted (or not authenticated) as the
	// characteristic's read security requires, is skipped and returns ok: the host does not check that for a characteristic without
	// read, and a subscription is restored at a reconnect before the link is encrypted.
	ResultStatus SendToPeer(
		uint8 index,
		bt_conn *conn,
		const bt_gatt_attr *attribute,
		BleAdapter::Security security,
		const uint8 *data,
		uint16 length)
	{
		bool notify = bt_gatt_is_subscribed(conn, attribute, BT_GATT_CCC_NOTIFY);
		bool indicate = !notify && bt_gatt_is_subscribed(conn, attribute, BT_GATT_CCC_INDICATE);
		if (!notify && !indicate) {
			return ResultStatus::ok;
		}

		if (!LinkMeets(conn, security)) {
			return ResultStatus::ok;
		}

		// The ATT header takes 3 bytes of the MTU. A value that does not fit is refused for this peer, and nothing is sent to it.
		if (static_cast<uint32>(length) + 3U > bt_gatt_get_mtu(conn)) {
			return ResultStatus::invalidParameter;
		}

		if (notify) {
			void *tag = nullptr;
			if (!BleAttBudget::Take(index, tag)) {
				return ResultStatus::outOfMemory;
			}

			bt_gatt_notify_params params = {};
			params.attr = attribute;
			params.data = data;
			params.len = length;
			params.func = OnNotificationSent;
			params.user_data = tag;

			int rc = bt_gatt_notify_cb(conn, &params);
			if (rc != 0) {
				BleAttBudget::Give(tag);
			}

			return BleConversions::MapError(rc);
		}

		return SendIndication(index, conn, attribute, data, length);
	}


	// Sends one indication. The stack copies the value into the PDU at the call (gatt.c, gatt_indicate), so the data lives for the call only.
	ResultStatus SendIndication(uint8 index, bt_conn *conn, const bt_gatt_attr *attribute, const uint8 *data, uint16 length) {
		// One indication in flight per connection. It holds one buffer of the pool from the send until its confirmation.
		ResultStatus reservation = ReserveIndication(index, conn);
		if (reservation != ResultStatus::ok) {
			return reservation;
		}

		bt_gatt_indicate_params& params = indications[index];
		params = {};
		params.attr = attribute;
		params.data = data;
		params.len = length;
		params.func = OnIndicated;

		// A failed send gives no confirmation, so the reservation is released here.
		int rc = bt_gatt_indicate(conn, &params);
		if (rc != 0) {
			ReleaseIndication(index);
		}

		return BleConversions::MapError(rc);
	}


	// Takes the place of the indication in flight, and a buffer for it: busy when the connection has one, outOfMemory when only the host's
	// own buffer is left, and noConnection when the connection has ended since the caller took it. The caller holds a reference to the
	// connection object, so the slot has the same pointer only while the connection lasts.
	ResultStatus ReserveIndication(uint8 index, const bt_conn *conn) {
		ResultStatus result = ResultStatus::ok;

		System::CriticalSection(true);
		if (connections[index].conn != conn) {
			result = ResultStatus::noConnection;
		} else if (connections[index].indicationInFlight) {
			result = ResultStatus::busy;
		} else {
			connections[index].indicationInFlight = true;
		}

		System::CriticalSection(false);
		if (result != ResultStatus::ok) {
			return result;
		}

		void *tag = nullptr;
		bool taken = BleAttBudget::Take(index, tag);

		System::CriticalSection(true);
		bool current = connections[index].conn == conn;
		if (current) {
			connections[index].indicationInFlight = taken;
			connections[index].indicationTag = tag;
		}

		System::CriticalSection(false);
		if (!taken) {
			return ResultStatus::outOfMemory;
		}

		if (!current) {
			BleAttBudget::Give(tag);
			return ResultStatus::noConnection;
		}

		return ResultStatus::ok;
	}


	// Ends the indication in flight and gives its buffer back, once: the confirmation, a failed send and the end of the connection may each
	// come, and only the first one has an effect.
	void ReleaseIndication(uint8 index) {
		System::CriticalSection(true);
		bool held = connections[index].indicationInFlight;
		void *tag = connections[index].indicationTag;
		connections[index].indicationInFlight = false;
		System::CriticalSection(false);

		if (held) {
			BleAttBudget::Give(tag);
		}
	}


	// True when the link has at least the security that the characteristic's read security requires. Security is ordered: Open, Encrypted,
	// Authenticated.
	static bool LinkMeets(const bt_conn *conn, Security security) {
		return static_cast<int>(SecurityOfLevel(bt_conn_get_security(conn))) >= static_cast<int>(security);
	}


	// The one mapping of the host's security levels: level 1 is unencrypted, level 2 encrypted, levels 3 and 4 authenticated (conn.h,
	// bt_security_t). Without BT_SMP every link stays at level 1.
	static Security SecurityOfLevel(bt_security_t level) {
#if defined(CONFIG_BT_SMP)
		switch (level) {
			case BT_SECURITY_L2:
				return Security::Encrypted;

			case BT_SECURITY_L3:
			case BT_SECURITY_L4:
				return Security::Authenticated;

			default:
				return Security::Open;
		}
#else
		(void)level;
		return Security::Open;
#endif
	}


	// Runs in the Bluetooth receive work queue when the PDU is sent, with the tag of its buffer. The host does not call it for a PDU that it
	// drops at a disconnect, and then the budget starts again (HandleDisconnected()).
	static void OnNotificationSent(bt_conn *conn, void *tag) {
		(void)conn;
		BleAttBudget::Give(tag);
	}


	// Runs in the Bluetooth receive work queue when the confirmation arrives, or when the stack drops the indication at a disconnect.
	static void OnIndicated(bt_conn *conn, bt_gatt_indicate_params *params, uint8 err) {
		(void)params;
		(void)err;
		if (instance == nullptr || conn == nullptr) {
			return;
		}

		uint8 index = static_cast<uint8>(bt_conn_index(conn));
		if (index >= maxConnections) {
			return;
		}

		instance->ReleaseIndication(index);
	}


	void RegisterCallbacks() {
		if (callbacksRegistered) {
			return;
		}

		callbacksRegistered = true;
		k_work_init(&drainWork, OnDrainWork);

#if defined(CONFIG_BT_CONN)
		connectionCallbacks.connected = OnConnected;
		connectionCallbacks.disconnected = OnDisconnected;
		connectionCallbacks.recycled = OnRecycled;
#if defined(CONFIG_BT_SMP)
		connectionCallbacks.security_changed = OnSecurityChanged;
#endif
		bt_conn_cb_register(&connectionCallbacks);
#endif

#if defined(CONFIG_BT_CONN)
		gattCallbacks.att_mtu_updated = OnMtuUpdated;
		bt_gatt_cb_register(&gattCallbacks);
#endif
	}


	// The GATT table exists only with the peripheral role: without it the host has no GATT server to register the table in.
	ResultStatus BuildGattTable() {
#if defined(CONFIG_BT_PERIPHERAL)
		return gattTable.Build(services, OnSubscriptionChange, this);
#else
		return ResultStatus::ok;
#endif
	}


	ResultStatus RegisterGattTable() {
#if defined(CONFIG_BT_PERIPHERAL)
		return gattTable.Register();
#else
		return ResultStatus::ok;
#endif
	}


	void UnregisterGattTable() {
#if defined(CONFIG_BT_PERIPHERAL)
		gattTable.Unregister();
#endif
	}


	// Runs in the Bluetooth receive work queue. An error is the end of an attempt of the central role, and it is not a connection here.
	static void OnConnected(bt_conn *conn, uint8 err) {
		hostThread = k_current_get();
		if (instance == nullptr) {
			return;
		}

#if defined(CONFIG_BT_CENTRAL)
		instance->EndCentralAttempt(conn, err);
#endif

		if (err == 0) {
			instance->HandleConnected(conn);
		}
	}


	// Runs in the Bluetooth receive work queue, also for the connections that bt_disable() ends (conn.c, deferred_work). The reference is given
	// back here, so the host can free the connection object once its own last reference is gone. The Disconnected event waits for recycled,
	// because the StartAdvertising() call from a Disconnected event would still see the connection object (conn.h, the note at disconnected).
	// The GATT client ends first, so the completions of its operations come before the event. Its state is static, so it ends without an
	// adapter too.
	static void OnDisconnected(bt_conn *conn, uint8 reason) {
		(void)reason;
#if defined(CONFIG_BT_GATT_CLIENT)
		BleGattClient::ConnectionEnded(bt_conn_index(conn));
#endif

		if (instance != nullptr) {
			instance->HandleDisconnected(conn);
		}
	}


	// Runs in the system work queue each time a connection object is freed (conn.c, notify_recycled_conn_slot). It carries no argument, so
	// the work item raises the Disconnected of every marked slot. The adapter is reached only from that item, which Stop() waits for.
	static void OnRecycled() {
		System::CriticalSection(true);
		connectionRecycled = true;
		System::CriticalSection(false);
		k_work_submit(&drainWork);
	}


#if defined(CONFIG_BT_SMP)
	// Runs when the encryption of a link changes, or when a pairing fails (conn.h, security_changed). An error is a failed pairing.
	static void OnSecurityChanged(bt_conn *conn, bt_security_t level, bt_security_err err) {
		(void)level;
		if (instance == nullptr) {
			return;
		}

		instance->HandleSecurityChanged(conn, err);
	}


	// A failed pairing calls security_changed with its error, and then pairing_failed with the same error, when the keys were not
	// distributed (smp.c, smp_pairing_complete: lines 1997-2013, where security_err is passed to both). With keys distributed only
	// pairing_failed is called. An encryption that fails with no pairing calls security_changed alone (smp.c, line 3109, and the
	// encryption events of hci_core.c, lines 2518, 2571, 2600 and 2641). So the second call is matched by its reason, which the host takes
	// from the same variable, and an unmatched pairing_failed is raised. Residual: a stale marker of an encryption failure, followed in the
	// same connection by a pairing that distributed its keys and failed with the same reason, would hide that one event.
	void HandleSecurityChanged(bt_conn *conn, bt_security_err err) {
		uint8 index = static_cast<uint8>(bt_conn_index(conn));
		ConnectionHandle handle = static_cast<ConnectionHandle>(index);
		if (err == BT_SECURITY_ERR_SUCCESS) {
			System::CriticalSection(true);
			if (index < maxConnections) {
				connections[index].failureReported = false;
			}

			System::CriticalSection(false);
			PostEvent(Event::SecurityChanged, handle);
			return;
		}

		// Every error is a failed attempt, also an encryption that fails with no pairing. The marker records the reason, so that a
		// pairing_failed call with the same reason, which the host makes for the same attempt, is not raised again.
		System::CriticalSection(true);
		if (index < maxConnections) {
			connections[index].failureReported = true;
			connections[index].failureReason = static_cast<uint8>(err);
		}

		System::CriticalSection(false);
		PostEvent(Event::PairingFailed, handle);
	}


	// Runs in the host's pairing code for each failed pairing (conn.h, bt_conn_auth_info_cb).
	static void OnPairingFailed(bt_conn *conn, bt_security_err reason) {
		if (instance == nullptr) {
			return;
		}

		instance->HandlePairingFailed(conn, reason);
	}


	void HandlePairingFailed(bt_conn *conn, bt_security_err reason) {
		uint8 index = static_cast<uint8>(bt_conn_index(conn));
		bool reported = false;

		System::CriticalSection(true);
		if (index < maxConnections) {
			reported = connections[index].failureReported && connections[index].failureReason == static_cast<uint8>(reason);
			connections[index].failureReported = false;
		}

		System::CriticalSection(false);

		if (!reported) {
			PostEvent(Event::PairingFailed, static_cast<ConnectionHandle>(index));
		}
	}
#endif


	// The pairing asks for a passkey that this device shows. It runs in the host's pairing code, which the host calls from its receive
	// work queue (smp.c, the passkey display of the auth callbacks).
	static void OnPasskeyDisplay(bt_conn *conn, unsigned int passkey) {
		if (instance == nullptr || instance->onPasskeyDisplay == nullptr) {
			return;
		}

		instance->onPasskeyDisplay(static_cast<ConnectionHandle>(bt_conn_index(conn)), static_cast<uint32>(passkey));
	}


	// The host requires a cancel callback with an interactive one (conn.c, bt_conn_auth_cb_register). Nothing is pending to cancel here.
	static void OnPairingCancelled(bt_conn *conn) {
		(void)conn;
	}


	// Runs in the Bluetooth receive work queue. The host reports the MTU before bt_conn_connected() (conn.c), so an MTU of a connection that
	// the slot does not hold yet is kept, and HandleConnected() posts it after the Connected event.
	static void OnMtuUpdated(bt_conn *conn, uint16 tx, uint16 rx) {
		(void)tx;
		(void)rx;
		if (instance == nullptr) {
			return;
		}

		instance->HandleMtuUpdated(conn);
	}


	void HandleMtuUpdated(bt_conn *conn) {
		uint8 index = static_cast<uint8>(bt_conn_index(conn));
		if (index >= maxConnections) {
			return;
		}

		System::CriticalSection(true);
		bool held = connections[index].conn != conn;
		if (held) {
			connections[index].mtuPending = true;
		}

		System::CriticalSection(false);
		if (!held) {
			PostEvent(Event::MtuChanged, static_cast<ConnectionHandle>(index));
		}
	}


	// Runs in the Bluetooth receive work queue. When recycled has not posted the Disconnected of an earlier connection on this index, it is
	// posted here, before the Connected of this connection. The Connected and the MTU that came before it follow, and the three are appended
	// in one critical section, so no other entry comes between them.
	void HandleConnected(bt_conn *conn) {
		uint8 index = bt_conn_index(conn);
		if (index >= maxConnections) {
			return;
		}

#if defined(CONFIG_BT_CTLR_TX_PWR_DYNAMIC_CONTROL)
		ApplyConnectionTxPower(conn);
#endif

		bool central = IsCentral(conn);
		BleAttBudget::Restart(index);

		System::CriticalSection(true);
		ConnectionSlot &slot = connections[index];
		if (slot.disconnectPending) {
			slot.disconnectPending = false;
			AppendLocked(Event::Disconnected, index);
		}

		slot.conn = bt_conn_ref(conn);
		slot.generation++;
		slot.central = central;
		slot.indicationInFlight = false;
		slot.failureReported = false;

		// A peer that connects ends the advertising without an event, so the duration must not raise AdvertisingStopped for it. A connection
		// that this device asked for leaves the advertising alone.
		if (!central) {
			advertisingRunning = false;
		}

		AppendLocked(Event::Connected, index);
		if (slot.mtuPending) {
			slot.mtuPending = false;
			AppendLocked(Event::MtuChanged, index);
		}

		bool start = StartDrainLocked();
		System::CriticalSection(false);

#if defined(CONFIG_BT_PERIPHERAL)
		if (!central) {
			k_work_cancel_delayable(&advertisingTimeout);
		}
#endif

		if (start) {
			Drain();
		}
	}


	void HandleDisconnected(bt_conn *conn) {
		uint8 index = bt_conn_index(conn);
		if (index >= maxConnections) {
			return;
		}

		bt_conn *held = nullptr;
		System::CriticalSection(true);
		if (connections[index].conn == conn) {
			held = connections[index].conn;
			connections[index].conn = nullptr;
			connections[index].indicationInFlight = false;
			connections[index].disconnectPending = true;
			connections[index].mtuPending = false;
			connections[index].failureReported = false;
		}

		System::CriticalSection(false);

		if (held != nullptr) {
			BleAttBudget::Restart(index);
			bt_conn_unref(held);
		}
	}


	// Stop(): the host reports the end of each connection in its own work queue, and that may be after bt_disable() has returned (conn.c,
	// bt_conn_set_state and deferred_work). Another thread waits for these reports. The host's thread cannot, so it ends the connections
	// here, and the reports that come later find nothing to do.
	void EndConnections() {
		for (uint8 index = 0; index < maxConnections; index++) {
			if (hostThread != k_current_get()) {
				while (connections[index].conn != nullptr) {
					k_sleep(K_MSEC(1));
				}

				continue;
			}

			if (connections[index].conn != nullptr) {
#if defined(CONFIG_BT_GATT_CLIENT)
				BleGattClient::Abandon(index);
#endif
				HandleDisconnected(connections[index].conn);
			}
		}
	}


	// Appends the Disconnected of each slot whose connection has ended, and clears its mark in the same critical section.
	void PostPendingDisconnects() {
		System::CriticalSection(true);
		for (uint8 index = 0; index < maxConnections; index++) {
			if (connections[index].disconnectPending) {
				connections[index].disconnectPending = false;
				AppendLocked(Event::Disconnected, index);
			}
		}

		System::CriticalSection(false);
	}


	// Appends an event and drains the queue when nobody else does.
	void PostEvent(Event event, ConnectionHandle connection) {
		System::CriticalSection(true);
		AppendLocked(event, connection);
		bool start = StartDrainLocked();
		System::CriticalSection(false);
		if (start) {
			Drain();
		}
	}


	// The caller holds the critical section. The entry carries the generation of the connection that has the slot, or that had it last.
	void AppendLocked(Event event, ConnectionHandle connection) {
		QueueEntry entry;
		entry.event = event;
		entry.connection = connection;
		if (connection < maxConnections) {
			entry.generation = connections[connection].generation;
			entry.central = connections[connection].central;
		}

		queue.Push(entry);
	}


	// Appends a subscription change of a characteristic and a connection. The system work queue drains the queue after it, so the host has
	// stored the value by then (gatt.c, bt_gatt_attr_write_ccc).
	static void OnSubscriptionChange(void *context, BleAdapter::Characteristic &characteristic, ConnectionHandle connection, bool notify, bool indicate) {
		BleAdapterZephyr *adapter = static_cast<BleAdapterZephyr *>(context);
		if (adapter != nullptr) {
			adapter->AppendSubscription(characteristic, connection, notify, indicate);
		}
	}


	void AppendSubscription(BleAdapter::Characteristic &characteristic, ConnectionHandle connection, bool notify, bool indicate) {
		if (characteristic.onSubscribe == nullptr || connection >= maxConnections) {
			return;
		}

		QueueEntry entry;
		entry.connection = connection;
		entry.characteristic = &characteristic;
		entry.notify = notify;
		entry.indicate = indicate;

		System::CriticalSection(true);
		entry.generation = connections[connection].generation;
		queue.Push(entry);
		System::CriticalSection(false);
		k_work_submit(&drainWork);
	}


	// Runs in the system work queue after a subscription change and after the host has freed a connection object.
	static void OnDrainWork(k_work *work) {
		(void)work;
		if (instance == nullptr) {
			return;
		}

		System::CriticalSection(true);
		bool recycled = connectionRecycled;
		connectionRecycled = false;
		System::CriticalSection(false);
		if (recycled) {
			instance->PostPendingDisconnects();
		}

		instance->DrainIfIdle();
	}


	// Takes the work item out of the system work queue, and waits for its handler unless this is the thread that runs it.
	static void CancelDrainWork() {
		if (k_current_get() == k_work_queue_thread_get(&k_sys_work_q)) {
			k_work_cancel(&drainWork);
			return;
		}

		struct k_work_sync sync = {};
		k_work_cancel_sync(&drainWork, &sync);
	}


	// Drains the queue when nobody else does.
	void DrainIfIdle() {
		System::CriticalSection(true);
		bool start = StartDrainLocked();
		System::CriticalSection(false);
		if (start) {
			Drain();
		}
	}


	// The caller holds the critical section. Takes the drain for the calling thread when nobody has it.
	bool StartDrainLocked() {
		if (draining) {
			return false;
		}

		draining = true;
		drainingThread = k_current_get();
		return true;
	}


	// Raises the entries in order. An entry leaves the queue before its callback runs, so a callback may post events and stop the adapter.
	// The critical section that finds the queue empty also gives the drain up, so an entry that comes later starts another one.
	void Drain() {
		for (;;) {
			QueueEntry entry;
			System::CriticalSection(true);
			bool any = queue.Pop(entry);
			if (!any) {
				draining = false;
				drainingThread = nullptr;
			}

			System::CriticalSection(false);
			if (!any) {
				return;
			}

			Raise(entry);
		}
	}


	// Stop(): returns when every entry has been raised. The thread that drains cannot wait for itself, so it raises the rest here, and its
	// drain finds an empty queue when the callback returns. Another thread drains itself, or waits for the drain that runs.
	void DrainUntilEmpty() {
		System::CriticalSection(true);
		bool inCallback = draining && drainingThread == k_current_get();
		System::CriticalSection(false);

		bool any = inCallback;
		while (any) {
			QueueEntry entry;
			System::CriticalSection(true);
			any = queue.Pop(entry);
			System::CriticalSection(false);
			if (any) {
				Raise(entry);
			}
		}

		if (inCallback) {
			return;
		}

		for (;;) {
			System::CriticalSection(true);
			bool idle = !draining && queue.IsEmpty();
			bool mine = !idle && StartDrainLocked();
			System::CriticalSection(false);

			if (idle) {
				return;
			}

			if (mine) {
				Drain();
			} else {
				k_sleep(K_MSEC(1));
			}
		}
	}


	// Raises one entry. A subscription change, MtuChanged and SecurityChanged speak of the state of a connection, so they are left out when that
	// connection has ended: its handle may already name another one. The other events are raised in any case.
	void Raise(const QueueEntry &entry) {
		bt_conn *conn = AcquireConnection(entry);
		bool current = conn != nullptr;
		if (current) {
			bt_conn_unref(conn);
		}

		if (entry.IsSubscription()) {
			if (current) {
				RaiseSubscription(*entry.characteristic, entry.connection, entry.notify, entry.indicate);
			}

			return;
		}

		bool speaksOfState = entry.event == Event::MtuChanged || entry.event == Event::SecurityChanged;
		if (speaksOfState && !current) {
			return;
		}

		// The subscriptions end with their connection, and the application hears of that first.
		if (entry.event == Event::Disconnected) {
			for (uint8 index = 0; index < gattTable.GetCharacteristicCount(); index++) {
				RaiseSubscription(*gattTable.GetRecord(index).owner, entry.connection, false, false);
			}
		}

		RaiseEvent(entry.event, entry.connection);

#if defined(CONFIG_BT_PERIPHERAL)
		if (entry.event == Event::Connected || entry.event == Event::SecurityChanged) {
			RaiseRestoredSubscriptions(entry);
		}
#endif
	}


	// Calls onSubscribe when the flags are not the ones that the application was told last. The callback is copied in the critical section, so a
	// characteristic that is detached meanwhile is not called through a null one.
	void RaiseSubscription(Characteristic &characteristic, ConnectionHandle connection, bool notify, bool indicate) {
		if (!gattTable.Tell(characteristic, connection, notify, indicate)) {
			return;
		}

		System::CriticalSection(true);
		Callback::Function<void(ConnectionHandle connection, bool notify, bool indicate)> onSubscribe = characteristic.onSubscribe;
		System::CriticalSection(false);
		if (onSubscribe != nullptr) {
			onSubscribe(connection, notify, indicate);
		}
	}


#if defined(CONFIG_BT_PERIPHERAL)
	// A bonded peer comes back with the subscriptions it had, and the host restores them with no write (gatt.c, update_ccc). The application is
	// told of each one as soon as the link is as secure as the characteristic's readSecurity: Notify() skips the peer until then.
	void RaiseRestoredSubscriptions(const QueueEntry &entry) {
		for (uint8 index = 0; index < gattTable.GetCharacteristicCount(); index++) {
			const auto &record = gattTable.GetRecord(index);
			if (!record.owner->properties.notify && !record.owner->properties.indicate) {
				continue;
			}

			// A callback of an earlier characteristic may have ended the connection.
			bt_conn *conn = AcquireConnection(entry);
			if (conn == nullptr) {
				return;
			}

			bool notify = bt_gatt_is_subscribed(conn, record.valueAttribute, BT_GATT_CCC_NOTIFY);
			bool indicate = bt_gatt_is_subscribed(conn, record.valueAttribute, BT_GATT_CCC_INDICATE);
			bool secure = LinkMeets(conn, record.owner->readSecurity);
			bt_conn_unref(conn);
			if (secure && (notify || indicate)) {
				RaiseSubscription(*record.owner, entry.connection, notify, indicate);
			}
		}
	}
#endif


	// The reference of the connection that the entry speaks of, or nullptr when that one has ended.
	bt_conn *AcquireConnection(const QueueEntry &entry) {
		bt_conn *conn = nullptr;

		System::CriticalSection(true);
		if (entry.connection < maxConnections && connections[entry.connection].conn != nullptr && connections[entry.connection].generation == entry.generation) {
			conn = bt_conn_ref(connections[entry.connection].conn);
		}

		System::CriticalSection(false);
		return conn;
	}


	// Advertising and scan intervals are counted in units of 0.625 ms (bluetooth.h, the scan and advertising parameters).
	static constexpr uint16 MsToUnits(uint32 ms) {
		return static_cast<uint16>(ms * 8 / 5);
	}


	// The reference of a connection for the caller, or nullptr when the handle has no connection. The caller gives it back with bt_conn_unref().
	bt_conn *AcquireConnection(ConnectionHandle connection) {
		bt_conn *conn = nullptr;

		System::CriticalSection(true);
		if (connection < maxConnections && connections[connection].conn != nullptr) {
			conn = bt_conn_ref(connections[connection].conn);
		}

		System::CriticalSection(false);
		return conn;
	}


	static void ReleaseConnection(bt_conn *conn) {
		if (conn != nullptr) {
			bt_conn_unref(conn);
		}
	}


	// The role is set before the host reports the connection (hci_core.c, the role of the connection complete event).
	static bool IsCentral(const bt_conn *conn) {
		bt_conn_info info = {};
		return bt_conn_get_info(conn, &info) == 0 && info.role == BT_CONN_ROLE_CENTRAL;
	}


#if defined(CONFIG_BT_CENTRAL)
	// Runs in the Bluetooth work queue for each connected or failed connection. It ends the attempt of the central role when the
	// connection is the attempt's. The host gives the same error for a cancel and for a timeout (conn.c, the connected callback), so
	// ConnectCancelled is raised when CancelConnect() asked for the end. A success is raised as Connected by HandleConnected().
	// An attempt that ends before Connect() has the reference is recognised by its role, or, with an error, by its error code.
	void EndCentralAttempt(bt_conn *conn, uint8 err) {
		bt_conn *release = nullptr;
		bool ended = false;
		bool cancelled = false;
		System::CriticalSection(true);
		if (centralBusy) {
			if (centralAttempt == conn) {
				ended = true;
				release = centralAttempt;
				centralAttempt = nullptr;
			} else if (centralAttempt == nullptr && IsCentralAttempt(conn, err)) {
				ended = true;
				centralEnded = true;
			}
		}

		if (ended) {
			centralBusy = false;
			cancelled = centralCancelRequested;
		}

		System::CriticalSection(false);

		// The reference of the attempt is released after the host's callbacks. The host holds its own reference until then.
		if (release != nullptr) {
			bt_conn_unref(release);
		}

		if (ended && err != 0) {
			PostEvent(cancelled ? Event::ConnectCancelled : Event::ConnectFailed, invalidConnection);
		}
	}


	// A success is the attempt's when the connection has the central role. An error is the attempt's unless it is the advertising timeout of
	// the peripheral role (hci_core.c, enh_conn_complete_error_handle).
	static bool IsCentralAttempt(const bt_conn *conn, uint8 err) {
		if (err != 0) {
			return err != BT_HCI_ERR_ADV_TIMEOUT;
		}

		return IsCentral(conn);
	}


	// Stop(): the radio is off, so an attempt that still runs has ended, and the host may not report it. A Connect() that has not got its
	// reference yet finds centralEnded and releases it.
	void AbandonCentralAttempt() {
		System::CriticalSection(true);
		bool running = centralBusy;
		bt_conn *release = centralAttempt;
		centralAttempt = nullptr;
		centralBusy = false;
		if (running && release == nullptr) {
			centralEnded = true;
		}

		System::CriticalSection(false);

		if (release != nullptr) {
			bt_conn_unref(release);
		}

		if (running) {
			PostEvent(Event::ConnectCancelled, invalidConnection);
		}
	}
#endif


#if defined(CONFIG_BT_CTLR_TX_PWR_DYNAMIC_CONTROL)
	// Writes the level of one handle with the vendor command (samples/bluetooth/hci_pwr_ctrl). The level the controller chose comes back in
	// selected. The status of the answer is checked too.
	ResultStatus WriteTxPower(uint8 handleType, uint16 handle, int8 requested, int8 &selected) {
		net_buf *buf = bt_hci_cmd_alloc(K_FOREVER);
		if (buf == nullptr) {
			return ResultStatus::outOfMemory;
		}

		bt_hci_cp_vs_write_tx_power_level *request = reinterpret_cast<bt_hci_cp_vs_write_tx_power_level *>(
			net_buf_add(buf, sizeof(bt_hci_cp_vs_write_tx_power_level)));
		request->handle_type = handleType;
		request->handle = sys_cpu_to_le16(handle);
		request->tx_power_level = requested;

		net_buf *response = nullptr;
		int rc = bt_hci_cmd_send_sync(BT_HCI_OP_VS_WRITE_TX_POWER_LEVEL, buf, &response);
		if (rc != 0) {
			return BleConversions::MapError(rc);
		}

		const bt_hci_rp_vs_write_tx_power_level *answer = reinterpret_cast<const bt_hci_rp_vs_write_tx_power_level *>(response->data);
		uint8 status = answer->status;
		selected = answer->selected_tx_power;
		net_buf_unref(response);
		return (status == 0) ? ResultStatus::ok : ResultStatus::error;
	}


	// Gives a connection that begins the TX power the application set. A failure is not reported: the connection keeps the default level.
	void ApplyConnectionTxPower(bt_conn *conn) {
		int8 level = 0;
		bool set = false;

		System::CriticalSection(true);
		level = txPowerDbm;
		set = txPowerSet;
		System::CriticalSection(false);

		uint16 handle = 0;
		if (!set || bt_hci_get_conn_handle(conn, &handle) != 0) {
			return;
		}

		int8 selected = 0;
		WriteTxPower(BT_HCI_VS_LL_HANDLE_TYPE_CONN, handle, level, selected);
	}
#endif


	// Builds the advertising and scan response structures. A raw advertising or scan response is copied as given. The name goes into the
	// scan response when it does not fit the advertisement.
	ResultStatus BuildAdvertisingPayload(const AdvertisingConfig& config, AdvertisingPayload& payload) {
		if (config.serviceUuidCount > maxAdvertisedUuids) {
			return ResultStatus::outOfRange;
		}

		if (config.serviceUuidCount > 0 && config.serviceUuids == nullptr) {
			return ResultStatus::invalidParameter;
		}

		if (config.manufacturerDataSize > 0 && config.manufacturerData == nullptr) {
			return ResultStatus::invalidParameter;
		}

		if (config.advertisingData.size() > BleAdapter::maxLegacyDataSize || config.scanResponseData.size() > BleAdapter::maxLegacyDataSize) {
			return ResultStatus::invalidParameter;
		}

		bool nameInResponse = false;
		if (config.advertisingData.empty()) {
			ResultStatus status = BuildFields(config, payload, nameInResponse);
			if (status != ResultStatus::ok) {
				return status;
			}
		} else {
			std::memcpy(payload.advertisingBytes, config.advertisingData.data(), config.advertisingData.size());
			payload.advertisingSize = static_cast<uint8>(config.advertisingData.size());
		}

		if (!config.scanResponseData.empty()) {
			std::memcpy(payload.responseBytes, config.scanResponseData.data(), config.scanResponseData.size());
			payload.responseSize = static_cast<uint8>(config.scanResponseData.size());
		} else if (nameInResponse) {
			AdvertisingDataBuilder response(std::span<uint8, BleAdapter::maxLegacyDataSize>(payload.responseBytes));
			if (response.AddCompleteName(parameters.deviceName) != ResultStatus::ok) {
				return ResultStatus::invalidParameter;
			}

			payload.responseSize = static_cast<uint8>(response.GetSize());
		}

		ResultStatus status = ParseStructures(payload.advertisingBytes, payload.advertisingSize, payload.advertising, payload.advertisingCount);
		if (status != ResultStatus::ok) {
			return status;
		}

		return ParseStructures(payload.responseBytes, payload.responseSize, payload.response, payload.responseCount);
	}


	// The advertising fields of the config: flags, service UUIDs, manufacturer data and the name. The manufacturer data's first two bytes are
	// the company identifier, sent little-endian as the builder writes it.
	ResultStatus BuildFields(const AdvertisingConfig& config, AdvertisingPayload& payload, bool& nameInResponse) {
		AdvertisingDataBuilder builder(std::span<uint8, BleAdapter::maxLegacyDataSize>(payload.advertisingBytes));
		ResultStatus status = builder.AddFlags(AdvertisingDataBuilder::flagGeneralDiscoverable | AdvertisingDataBuilder::flagBrEdrNotSupported);
		if (status != ResultStatus::ok) {
			return status;
		}

		uint16 uuids16[maxAdvertisedUuids] = {};
		BleAdapter::Uuid uuids128[maxAdvertisedUuids] = {};
		uint8 count16 = 0;
		uint8 count128 = 0;
		for (uint8 index = 0; index < config.serviceUuidCount; index++) {
			const BleAdapter::Uuid& uuid = config.serviceUuids[index];
			if (uuid.size == 2) {
				uuids16[count16] = ByteConverter::Get<uint16, ByteOrder::big>(uuid.bytes, 0);
				count16++;
			} else if (uuid.size == BleAdapter::Uuid::maxSize) {
				uuids128[count128] = uuid;
				count128++;
			} else {
				return ResultStatus::invalidParameter;
			}
		}

		status = builder.AddUuids16(std::span<const uint16>(uuids16, count16));
		if (status != ResultStatus::ok) {
			return status;
		}

		status = builder.AddUuids128(std::span<const BleAdapter::Uuid>(uuids128, count128));
		if (status != ResultStatus::ok) {
			return status;
		}

		if (config.manufacturerDataSize > 0) {
			if (config.manufacturerDataSize < 2) {
				return ResultStatus::invalidParameter;
			}

			uint16 company = ByteConverter::Get<uint16, ByteOrder::little>(config.manufacturerData, 0);
			status = builder.AddManufacturerData(company, std::span<const uint8>(config.manufacturerData + 2, config.manufacturerDataSize - 2U));
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		if (config.includeName && parameters.deviceName != nullptr) {
			status = builder.AddCompleteName(parameters.deviceName);
			if (status == ResultStatus::outOfRange) {
				nameInResponse = true;
			} else if (status != ResultStatus::ok) {
				return status;
			}
		}

		payload.advertisingSize = static_cast<uint8>(builder.GetSize());
		return ResultStatus::ok;
	}


	// Splits the advertising structures (length, type, value) into bt_data entries that point into the bytes. A zero length ends the data.
	static ResultStatus ParseStructures(const uint8 *bytes, uint8 size, bt_data (&structures)[AdvertisingPayload::maxStructures], uint8& count) {
		count = 0;
		uint8 offset = 0;
		while (offset < size) {
			uint8 length = bytes[offset];
			if (length == 0) {
				break;
			}

			if (static_cast<uint16>(offset + 1 + length) > size) {
				return ResultStatus::invalidParameter;
			}

			bt_data& structure = structures[count];
			structure.type = bytes[offset + 1];
			structure.data_len = static_cast<uint8>(length - 1);
			structure.data = &bytes[offset + 2];
			count++;
			offset = static_cast<uint8>(offset + length + 1);
		}

		return ResultStatus::ok;
	}


	static void OnAdvertisingTimeout(k_work *work) {
		(void)work;
		if (instance != nullptr) {
			instance->HandleAdvertisingTimeout();
		}
	}


	static void OnScanTimeout(k_work *work) {
		(void)work;
		if (instance != nullptr) {
			instance->HandleScanTimeout();
		}
	}


	// Runs in the system work queue. The stop and the event happen only when the advertising still runs in the flag, so a connection or
	// StopAdvertising() that came first leaves nothing to report.
	void HandleAdvertisingTimeout() {
		timeoutThread = k_current_get();

		System::CriticalSection(true);
		bool wasRunning = advertisingRunning;
		advertisingRunning = false;
		System::CriticalSection(false);

		if (wasRunning) {
			bt_le_adv_stop();
			PostEvent(Event::AdvertisingStopped, invalidConnection);
		}

		timeoutThread = nullptr;
	}


	// As HandleAdvertisingTimeout(), for the scan.
	// Ends the scan that runs. True for the one caller that ended it, with the host's status in rc. A scan that the host could not stop goes on.
	bool EndScan(int& rc) {
		System::CriticalSection(true);
		bool mine = scanState == ScanState::running;
		if (mine) {
			scanState = ScanState::stopping;
		}

		System::CriticalSection(false);
		if (!mine) {
			return false;
		}

		// -EALREADY: the host has no scan (scan.c, bt_le_scan_stop).
		rc = bt_le_scan_stop();
		if (rc == -EALREADY) {
			rc = 0;
		}

		System::CriticalSection(true);
		scanState = (rc == 0) ? ScanState::idle : ScanState::running;
		if (rc == 0) {
			scanCallback = nullptr;
		}

		System::CriticalSection(false);
		return true;
	}


	void HandleScanTimeout() {
		timeoutThread = k_current_get();

		int rc = 0;
		if (EndScan(rc) && rc == 0) {
			PostEvent(Event::ScanStopped, invalidConnection);
		}

		timeoutThread = nullptr;
	}


	// Runs in the Bluetooth receive work queue for each advertising report of the scan. The callback is copied under the lock, so
	// StopScan() can clear it at the same time.
	static void OnScanReport(const bt_addr_le_t *address, int8 rssi, uint8 advertisingType, net_buf_simple *buffer) {
		if (instance == nullptr) {
			return;
		}

		Callback::Function<void(const ScanResult& result)> callback;
		System::CriticalSection(true);
		callback = instance->scanCallback;
		System::CriticalSection(false);
		if (callback == nullptr) {
			return;
		}

		ScanResult result;
		result.address = BleConversions::ToAddress(*address);
		result.rssi = rssi;
		result.data = buffer->data;
		result.dataSize = static_cast<uint8>(buffer->len);
		result.connectable = (advertisingType == BT_GAP_ADV_TYPE_ADV_IND) || (advertisingType == BT_GAP_ADV_TYPE_ADV_DIRECT_IND);
		result.scanResponse = (advertisingType == BT_GAP_ADV_TYPE_SCAN_RSP);
		callback(result);
	}
};
