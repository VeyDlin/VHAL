#pragma once
#include <Adapter/BleAdapter.h>
#include "Ble/BleConversions.h"
#include "Ble/BleGattTable.h"
#include <Protocols/Ble/AdvertisingDataBuilder.h>
#include <cstdint>
#include <span>
#include <zephyr/kernel.h>
#include <zephyr/net_buf.h>
#include <zephyr/bluetooth/bluetooth.h>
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
// the peripheral role is CONFIG_BT_PERIPHERAL, the observer role CONFIG_BT_OBSERVER. The connection table needs CONFIG_BT_CONN, which
// the peripheral role selects.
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

	// The ATT buffers of the host's pool. Only the peripheral role has ATT, so an observer-only build has none.
#if defined(CONFIG_BT_PERIPHERAL)
	static constexpr uint16 attTxBufferCount = CONFIG_BT_ATT_TX_COUNT;
#else
	static constexpr uint16 attTxBufferCount = 0;
#endif

	// The host's connection table. Without CONFIG_BT_CONN there is no connection, and one entry keeps the array non-empty.
#if defined(CONFIG_BT_CONN)
	static constexpr uint8 maxConnections = CONFIG_BT_MAX_CONN;
#else
	static constexpr uint8 maxConnections = 1;
#endif


private:
	// The state of one connection, indexed by bt_conn_index(). The adapter holds one reference to the host's connection object from
	// connected until disconnected. disconnectPending marks the slot for the Disconnected event, which recycled raises.
	struct ConnectionSlot {
		bt_conn *conn = nullptr;
		uint16 generation = 0;
		uint16 pendingNotifications = 0;
		bool indicationInFlight = false;
		bool disconnectPending = false;
	};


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
	bt_conn_cb connectionCallbacks = {};
	bt_conn_auth_cb authCallbacks = {};
#if defined(CONFIG_BT_SMP)
	bt_conn_auth_info_cb authInfoCallbacks = {};
	bool authInfoRegistered = false;

	// The connection whose security_changed reported a failed pairing. Its pairing_failed call follows in the same host call.
	bt_conn *failureReported = nullptr;
#endif
	bt_gatt_cb gattCallbacks = {};
	bool callbacksRegistered = false;

	BleGattTable<maxServices, maxCharacteristics, maxDescriptors> gattTable;

	// One indication in flight per connection. The host keeps the parameters until the confirmation, so each slot has its own.
	bt_gatt_indicate_params indications[maxConnections] = {};

	// The durations of advertising and scanning run in the system work queue. timeoutThread is the thread of a duration handler while it
	// runs, so that Stop() called from a handler returns busy instead of waiting for the handler it runs in.
	k_work_delayable advertisingTimeout = {};
	k_work_delayable scanTimeout = {};
	k_tid_t timeoutThread = nullptr;

	// Written under the critical section. A handler and a stop race for the flag: whoever clears it ends the operation.
	bool advertisingRunning = false;
	bool scanRunning = false;
	Callback::Function<void(const ScanResult& result)> scanCallback;

	// Serialises the events that the system work queue raises, and Stop(), so that no event runs after Stop() returns.
	k_mutex eventGate = {};

	static inline BleAdapterZephyr *instance = nullptr;


public:
	// The advertising PDU limit of the contract, and the limits that the advertising and scan parameters are checked against.
	static constexpr uint8 maxAdvertisedUuids = 8;
	static constexpr uint16 minIntervalMs = 20;
	static constexpr uint16 maxIntervalMs = 10240;


	BleAdapterZephyr() {
		k_mutex_init(&eventGate);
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

		// The copy takes maxValueSize bytes of the calling thread's stack.
		uint8 snapshot[maxValueSize] = {};
		if (length > 0) {
			std::memcpy(snapshot, characteristic.GetValue(), length);
		}

		ResultStatus result = ResultStatus::ok;
		for (uint8 index = 0; index < maxConnections; index++) {
			bt_conn *conn = nullptr;
			uint16 generation = 0;

			System::CriticalSection(true);
			if (connections[index].conn != nullptr) {
				conn = bt_conn_ref(connections[index].conn);
				generation = connections[index].generation;
			}

			System::CriticalSection(false);

			if (conn == nullptr) {
				continue;
			}

			ResultStatus status = SendToPeer(index, conn, generation, attribute, characteristic.readSecurity, snapshot, length);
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

		// bt_le_adv_start() copies the structures into the advertising set (adv.c), so the payload is needed for the call only.
		int rc = bt_le_adv_start(&param, payload.advertising, payload.advertisingCount, payload.response, payload.responseCount);
		if (rc != 0) {
			return BleConversions::MapError(rc);
		}

		System::CriticalSection(true);
		advertisingRunning = true;
		System::CriticalSection(false);

		if (config.durationMs > 0) {
			k_work_schedule(&advertisingTimeout, K_MSEC(config.durationMs));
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
		System::CriticalSection(true);
		bool busyNow = scanRunning;
		if (!busyNow) {
			scanCallback = onResult;
		}

		System::CriticalSection(false);
		if (busyNow) {
			return ResultStatus::busy;
		}

		int rc = bt_le_scan_start(&param, OnScanReport);
		if (rc != 0) {
			System::CriticalSection(true);
			scanCallback = nullptr;
			System::CriticalSection(false);
			return BleConversions::MapError(rc);
		}

		System::CriticalSection(true);
		scanRunning = true;
		System::CriticalSection(false);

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

		System::CriticalSection(true);
		bool wasRunning = scanRunning;
		scanRunning = false;
		System::CriticalSection(false);
		k_work_cancel_delayable(&scanTimeout);

		if (!wasRunning) {
			return ResultStatus::ok;
		}

		int rc = bt_le_scan_stop();
		System::CriticalSection(true);
		scanCallback = nullptr;
		System::CriticalSection(false);
		return BleConversions::MapError(rc);
#else
		return ResultStatus::notSupported;
#endif
	}


	// Turns the radio off. The advertising and the scan end, the connections end, and the services are taken out of the host. Every
	// Disconnected event of a connection that ends here is raised before Stop() returns, and no event runs after it. The adapter can be
	// started again with SetParameters().
	//
	// busy when called from a duration handler, since the handler is the thread that Stop() would wait for. bt_disable() itself may be
	// called from a host callback: the host supports it (hci_core.c, bt_disable(), bt_is_work_thread()).
	ResultStatus Stop() override {
		if (timeoutThread == k_current_get()) {
			return ResultStatus::busy;
		}

		if (!started) {
			return ResultStatus::ok;
		}

		// The durations are cancelled and a running handler is waited for. Its thread is not this one, as checked above.
		struct k_work_sync advertisingSync = {};
		struct k_work_sync scanSync = {};
		k_work_cancel_delayable_sync(&advertisingTimeout, &advertisingSync);
		k_work_cancel_delayable_sync(&scanTimeout, &scanSync);

		System::CriticalSection(true);
		advertisingRunning = false;
		scanRunning = false;
		scanCallback = nullptr;
		System::CriticalSection(false);

		int rc = bt_disable();
		if (rc != 0) {
			return BleConversions::MapError(rc);
		}

		UnregisterGattTable();
#if defined(CONFIG_BT_SMP)
		bt_conn_auth_cb_register(nullptr);
#endif

		// The gate keeps out a recycled event or a duration handler that is still running in the system work queue. The Disconnected events
		// of the connections that bt_disable() ended are raised here, under the gate, before the adapter forgets the callbacks.
		k_mutex_lock(&eventGate, K_FOREVER);
		RaiseMarkedDisconnects();

		System::CriticalSection(true);
		for (uint8 index = 0; index < maxConnections; index++) {
			connections[index].pendingNotifications = 0;
			connections[index].indicationInFlight = false;
			connections[index].disconnectPending = false;
			connections[index].generation++;
		}

		System::CriticalSection(false);

		started = false;
		instance = nullptr;
		k_mutex_unlock(&eventGate);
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


	// Not supported in this version. The read is an HCI command with the connection's HCI handle (BT_HCI_OP_READ_RSSI), and the public
	// API gives no way to get that handle: conn.h has no accessor, and the handle is only in conn_internal.h (uint16 handle, line 218).
	Result<int8> GetRssi(ConnectionHandle /*connection*/) override {
		return ResultStatus::notSupported;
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


	// Not supported in this version. The command waits for the controller with bt_hci_cmd_send_sync(), which cannot run in a host callback,
	// and the public API gives no way to know whether the caller is in one. The HCI command is the one in the design; see the report.
	ResultStatus SetTxPower(int8 /*dBm*/) override {
		return ResultStatus::notSupported;
	}


protected:
	ResultStatus Initialization() override {
		ResultStatus status = BeforeInitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		// The host has one radio, so another adapter that is started owns the callbacks.
		if (started || (instance != nullptr && instance != this)) {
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
		return peripheryState != PeripheryState::deinitialized && started;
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
	ResultStatus SendToPeer(uint8 index, bt_conn *conn, uint16 generation, const bt_gatt_attr *attribute, BleAdapter::Security security,
		const uint8 *data, uint16 length) {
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
			if (!ReserveNotification(index, generation)) {
				return ResultStatus::outOfMemory;
			}

			// The tag holds the slot and its generation. The host calls OnNotificationSent() with it, or drops the PDU at a disconnect.
			bt_gatt_notify_params params = {};
			params.attr = attribute;
			params.data = data;
			params.len = length;
			params.func = OnNotificationSent;
			params.user_data = reinterpret_cast<void *>(static_cast<uintptr_t>((static_cast<uintptr_t>(generation) << 8) | index));

			int rc = bt_gatt_notify_cb(conn, &params);
			if (rc != 0) {
				ReleaseNotification(index, generation);
			}

			return BleConversions::MapError(rc);
		}

		return SendIndication(index, conn, generation, attribute, data, length);
	}


	// Sends one indication. The stack copies the value into the PDU at the call (gatt.c, gatt_indicate), so the data lives for the call only.
	ResultStatus SendIndication(uint8 index, bt_conn *conn, uint16 generation, const bt_gatt_attr *attribute, const uint8 *data, uint16 length) {
		// One indication in flight per connection. It holds one buffer of the pool from the send until its confirmation, and the flag and
		// the buffer are taken together.
		ResultStatus reservation = ReserveIndication(index, generation);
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


	// Counts one more notification for the slot when the host's pool keeps a buffer for its own answers. The pool is shared by all
	// connections (att_pool, att.c, CONFIG_BT_ATT_TX_COUNT buffers), so the count sums every slot.
	bool ReserveNotification(uint8 index, uint16 generation) {
		bool reserved = false;

		System::CriticalSection(true);
		if (BufferAvailable() && connections[index].generation == generation) {
			connections[index].pendingNotifications++;
			reserved = true;
		}

		System::CriticalSection(false);
		return reserved;
	}


	// Reserves the buffer of an indication and sets the in-flight flag: busy when the connection has one, outOfMemory when the pool
	// would have no buffer left for the host, and noConnection when the connection has ended since the caller took it.
	ResultStatus ReserveIndication(uint8 index, uint16 generation) {
		ResultStatus result = ResultStatus::ok;

		System::CriticalSection(true);
		if (connections[index].generation != generation) {
			result = ResultStatus::noConnection;
		} else if (connections[index].indicationInFlight) {
			result = ResultStatus::busy;
		} else if (!BufferAvailable()) {
			result = ResultStatus::outOfMemory;
		} else {
			connections[index].indicationInFlight = true;
			connections[index].pendingNotifications++;
		}

		System::CriticalSection(false);
		return result;
	}


	// Releases the reservation of an indication, once: the flag is the record that it is held. The confirmation, a failed send and the end
	// of the connection each call it, and only the first one has an effect (the end of the connection clears the flag first).
	void ReleaseIndication(uint8 index) {
		System::CriticalSection(true);
		if (connections[index].indicationInFlight) {
			connections[index].indicationInFlight = false;
			if (connections[index].pendingNotifications > 0) {
				connections[index].pendingNotifications--;
			}
		}

		System::CriticalSection(false);
	}


	// The caller holds the critical section. A buffer is available when one more still leaves the host a buffer for its own answers.
	bool BufferAvailable() const {
		uint16 total = 0;
		for (uint8 slot = 0; slot < maxConnections; slot++) {
			total = static_cast<uint16>(total + connections[slot].pendingNotifications);
		}

		return static_cast<uint16>(total + 1U) < attTxBufferCount;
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


	void ReleaseNotification(uint8 index, uint16 generation) {
		System::CriticalSection(true);
		if (connections[index].generation == generation && connections[index].pendingNotifications > 0) {
			connections[index].pendingNotifications--;
		}

		System::CriticalSection(false);
	}


	// Runs in the Bluetooth receive work queue when the PDU is sent. A PDU that the host drops at a disconnect never runs it, so the
	// count of a connection is set to zero when the connection ends (HandleDisconnected). The tag's generation keeps a late call from
	// reaching a newer connection in the same slot.
	static void OnNotificationSent(bt_conn *conn, void *tag) {
		(void)conn;
		if (instance == nullptr) {
			return;
		}

		uintptr_t value = reinterpret_cast<uintptr_t>(tag);
		instance->ReleaseNotification(static_cast<uint8>(value & 0xFFU), static_cast<uint16>(value >> 8));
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

#if defined(CONFIG_BT_CONN)
		connectionCallbacks.connected = OnConnected;
		connectionCallbacks.disconnected = OnDisconnected;
		connectionCallbacks.recycled = OnRecycled;
#if defined(CONFIG_BT_SMP)
		connectionCallbacks.security_changed = OnSecurityChanged;
#endif
		bt_conn_cb_register(&connectionCallbacks);
#endif

#if defined(CONFIG_BT_PERIPHERAL)
		gattCallbacks.att_mtu_updated = OnMtuUpdated;
		bt_gatt_cb_register(&gattCallbacks);
#endif
	}


	// The GATT table exists only with the peripheral role: without it the host has no GATT server to register the table in.
	ResultStatus BuildGattTable() {
#if defined(CONFIG_BT_PERIPHERAL)
		return gattTable.Build(services);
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


	// Runs in the Bluetooth receive work queue. A failed attempt has err set: it is the central role's, and it is not a connection here.
	static void OnConnected(bt_conn *conn, uint8 err) {
		if (err != 0 || instance == nullptr) {
			return;
		}

		instance->HandleConnected(conn);
	}


	// Runs in the Bluetooth receive work queue, or in the thread that calls bt_disable() (Stop), while the disconnect runs. The reference
	// is given back here, so the host can free the connection object once its own last reference is gone. The Disconnected event waits
	// for recycled, because the StartAdvertising() call from a Disconnected event would still see the connection object (conn.h, the note
	// at disconnected).
	static void OnDisconnected(bt_conn *conn, uint8 reason) {
		(void)reason;
		if (instance == nullptr) {
			return;
		}

		instance->HandleDisconnected(conn);
	}


	// Runs in the system work queue each time a connection object is freed (conn.c, notify_recycled_conn_slot). It carries no argument, so
	// every marked slot is raised here: a mark is cleared when it is raised, so each disconnect is raised once.
	static void OnRecycled() {
		if (instance == nullptr) {
			return;
		}

		instance->RaiseMarkedDisconnects();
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


	// A failed pairing with keys already distributed calls only pairing_failed; a failed one without them calls security_changed with the
	// error and then pairing_failed too (smp.c, smp_pairing_complete). The first is the one to raise, and the second is recorded here and
	// skipped.
	void HandleSecurityChanged(bt_conn *conn, bt_security_err err) {
		ConnectionHandle handle = static_cast<ConnectionHandle>(bt_conn_index(conn));
		if (err == BT_SECURITY_ERR_SUCCESS) {
			RaiseEvent(Event::SecurityChanged, handle);
			return;
		}

		System::CriticalSection(true);
		failureReported = conn;
		System::CriticalSection(false);
		RaiseEvent(Event::PairingFailed, handle);
	}


	// Runs in the host's pairing code for each failed pairing (conn.h, bt_conn_auth_info_cb).
	static void OnPairingFailed(bt_conn *conn, bt_security_err reason) {
		(void)reason;
		if (instance == nullptr) {
			return;
		}

		instance->HandlePairingFailed(conn);
	}


	void HandlePairingFailed(bt_conn *conn) {
		bool reported = false;

		System::CriticalSection(true);
		if (failureReported == conn) {
			failureReported = nullptr;
			reported = true;
		}

		System::CriticalSection(false);

		if (!reported) {
			RaiseEvent(Event::PairingFailed, static_cast<ConnectionHandle>(bt_conn_index(conn)));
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


	static void OnMtuUpdated(bt_conn *conn, uint16 tx, uint16 rx) {
		(void)tx;
		(void)rx;
		if (instance == nullptr) {
			return;
		}

		instance->RaiseEvent(Event::MtuChanged, static_cast<ConnectionHandle>(bt_conn_index(conn)));
	}


	void HandleConnected(bt_conn *conn) {
		uint8 index = bt_conn_index(conn);
		if (index >= maxConnections) {
			return;
		}

		// A slot whose Disconnected is still marked was reused by the host before recycled ran. Its event goes out before the
		// Connected event of the new connection, so the old disconnect is not lost. The mark is taken under the lock, and the event runs outside it.
		bool flushOld = false;
		System::CriticalSection(true);
		if (connections[index].disconnectPending) {
			connections[index].disconnectPending = false;
			flushOld = true;
		}

		connections[index].conn = bt_conn_ref(conn);
		connections[index].generation++;
		connections[index].pendingNotifications = 0;
		connections[index].indicationInFlight = false;

		// A connection ends the advertising without an event, so the duration must not raise AdvertisingStopped for it.
		advertisingRunning = false;
		System::CriticalSection(false);
		k_work_cancel_delayable(&advertisingTimeout);

		if (flushOld) {
			RaiseEvent(Event::Disconnected, static_cast<ConnectionHandle>(index));
		}

		RaiseEvent(Event::Connected, static_cast<ConnectionHandle>(index));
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
			connections[index].generation++;
			connections[index].pendingNotifications = 0;
			connections[index].indicationInFlight = false;
			connections[index].disconnectPending = true;
		}

		System::CriticalSection(false);

		if (held != nullptr) {
			bt_conn_unref(held);
		}
	}


	// Raises Disconnected for every marked slot. The event gate keeps this out of a Stop() that is running.
	void RaiseMarkedDisconnects() {
		uint8 marked[maxConnections] = {};
		uint8 count = 0;

		k_mutex_lock(&eventGate, K_FOREVER);
		System::CriticalSection(true);
		for (uint8 index = 0; index < maxConnections; index++) {
			if (connections[index].disconnectPending) {
				connections[index].disconnectPending = false;
				marked[count] = index;
				count++;
			}
		}

		System::CriticalSection(false);

		for (uint8 position = 0; position < count; position++) {
			RaiseEvent(Event::Disconnected, static_cast<ConnectionHandle>(marked[position]));
		}

		k_mutex_unlock(&eventGate);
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
			k_mutex_lock(&eventGate, K_FOREVER);
			RaiseEvent(Event::AdvertisingStopped, invalidConnection);
			k_mutex_unlock(&eventGate);
		}

		timeoutThread = nullptr;
	}


	// As HandleAdvertisingTimeout(), for the scan.
	void HandleScanTimeout() {
		timeoutThread = k_current_get();

		System::CriticalSection(true);
		bool wasRunning = scanRunning;
		scanRunning = false;
		System::CriticalSection(false);

		if (wasRunning) {
			bt_le_scan_stop();
			System::CriticalSection(true);
			scanCallback = nullptr;
			System::CriticalSection(false);
			k_mutex_lock(&eventGate, K_FOREVER);
			RaiseEvent(Event::ScanStopped, invalidConnection);
			k_mutex_unlock(&eventGate);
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
