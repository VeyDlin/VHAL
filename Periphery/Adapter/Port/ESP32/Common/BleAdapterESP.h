#pragma once
#include <Adapter/BleAdapter.h>
#include <Utilities/Callback/Function.h>
#include <Utilities/Data/ByteConverter.h>
#include <Utilities/Time/Ticks.h>
#include <algorithm>
#include <cstring>
#include <iterator>
#include <type_traits>


using ABle = class BleAdapterESP;


// Bluetooth Low Energy on the ESP32 built-in radio, on the NimBLE host.
// The radio is one, so the application holds one instance. The NimBLE callbacks that carry no user argument (reset and
// sync) reach the adapter through instance.
//
// The NimBLE tables point at the Service, Characteristic and Descriptor objects of the application, so those objects must
// outlive the radio. The tables are built once, before the host starts.
//
// Deinitialization() is the way to stop the radio. It stops the NimBLE host, waits for the host task to leave, and
// deinitializes the host and the controller. Stop() is not supported. A restart after Deinitialization() follows the ESP-IDF
// sequence and has not been verified on hardware. A failed start releases the stack again, so SetParameters() can be called
// once more.
class BleAdapterESP : public BleAdapter {
public:
	static constexpr uint8 maxServices = 8;
	static constexpr uint8 maxCharacteristics = 32;
	static constexpr uint8 maxDescriptors = 32;
	static constexpr uint8 maxAdvertisedUuids = 8;
	static constexpr uint8 maxSubscriptions = 16;
	static constexpr uint8 maxClientOperations = 4;
	static constexpr uint8 maxRemoteSubscriptions = 8;
	static constexpr uint8 maxConnections = CONFIG_BT_NIMBLE_MAX_CONNECTIONS;
	static constexpr uint16 minIntervalMs = 20;
	static constexpr uint16 maxIntervalMs = 10240;


protected:
	// Each array holds its real entries and the NimBLE terminators. A service ends its characteristics with one zero entry, and a
	// characteristic ends its descriptors with one, so the characteristic terminators are at most maxServices and the descriptor
	// terminators at most maxCharacteristics. The uuids hold one entry per real service, characteristic and descriptor.
	ble_gatt_svc_def serviceDefs[maxServices + 1] = {};
	ble_gatt_chr_def characteristicDefs[maxCharacteristics + maxServices] = {};
	ble_gatt_dsc_def descriptorDefs[maxDescriptors + maxCharacteristics] = {};
	ble_uuid_any_t uuids[maxServices + maxCharacteristics + maxDescriptors] = {};
	uint8 ownAddressType = BLE_OWN_ADDR_PUBLIC;
	Callback::Function<void(const ScanResult& result)> scanCallback;


private:
	// The fill position of the GATT tables. The real counts are what the limits are checked against. The slots are the array
	// positions, which move on past the terminators too.
	struct TableCounts {
		uint8 services = 0;
		uint8 characteristics = 0;
		uint8 characteristicSlots = 0;
		uint8 descriptors = 0;
		uint8 descriptorSlots = 0;
		uint8 uuids = 0;
	};


	// One peer's subscription to one value handle. Only subscriptions with notify or indicate set are kept.
	struct Subscription {
		ConnectionHandle connection;
		uint16 valueHandle;
		bool notify;
		bool indicate;
	};


	enum class ClientOperationKind : uint8 { None, DiscoverServices, DiscoverCharacteristics, DiscoverDescriptors, Read, Write, Subscribe, Unsubscribe };


	// One GATT client operation in flight. The span and buffer members hold the caller's storage, and the callbacks are cleared
	// before the slot is freed, so the next operation on the slot never sees them.
	struct ClientOperation {
		ClientOperationKind kind = ClientOperationKind::None;
		ConnectionHandle connection = 0;
		bool overflow = false;
		uint16 count = 0;
		uint16 serviceEndHandle = 0;

		// The UUID of a service search. NimBLE reads it while the procedure runs, so it lives in the slot.
		ble_uuid_any_t uuid = {};

		std::span<RemoteService> services;
		std::span<RemoteCharacteristic> characteristics;
		std::span<RemoteDescriptor> descriptors;
		std::span<uint8> readBuffer;

		// The characteristic of a descriptor discovery, a subscription or an unsubscription.
		RemoteCharacteristic *characteristic = nullptr;

		CountCallback countCallback;
		CompletionCallback completionCallback;
	};


	// The subscription of one remote characteristic on one connection. Notifications for the value handle go to the
	// characteristic's onNotify.
	struct RemoteSubscription {
		ConnectionHandle connection = 0;
		uint16 valueHandle = 0;
		RemoteCharacteristic *characteristic = nullptr;
		bool inUse = false;
	};


	static constexpr uint32 hostSyncTimeoutMs = 5000;

	// The Client Characteristic Configuration bits (0x2902), the low byte of the value.
	static constexpr uint8 cccdNone = 0x00;
	static constexpr uint8 cccdNotify = 0x01;
	static constexpr uint8 cccdIndicate = 0x02;

	// The longest wait for the host task to leave nimble_port_run() after nimble_port_stop(). A task that stays longer
	// makes Deinitialization() return timeout, and nothing is deinitialized.
	static constexpr uint32 hostExitTimeoutMs = 1000;

	// The longest value a notification can carry: the ATT attribute length limit.
	static constexpr uint16 maxValueSize = BLE_ATT_ATTR_MAX_LEN;

	// The power levels of the ESP32 controller, from -12 dBm (index 0) to +9 dBm (index 7), in 3 dBm steps.
	static constexpr int8 txPowerDbm[8] = { -12, -9, -6, -3, 0, 3, 6, 9 };

	volatile bool hostSynced = false;
	static inline BleAdapterESP *instance = nullptr;

	// Set by the host task as it leaves nimble_port_run(), before it deletes itself. The teardown waits for it.
	volatile bool hostExited = false;

	// True from the start of the host task until a teardown has seen it exit.
	bool hostTaskCreated = false;

	// True from a successful nimble_port_init() until nimble_port_deinit() has run.
	bool stackInitialized = false;

	// Written in the host task and read by Notify() in the application task. Every access is inside a critical section.
	Subscription subscriptions[maxSubscriptions] = {};
	uint8 subscriptionCount = 0;

	// Subscriptions that did not fit into the table. Notify() does not reach those peers. The other peers are unaffected.
	uint32 refusedSubscriptions = 0;

	// True from Connect() until its attempt has ended. Written in the application task and read in the host task.
	volatile bool centralConnecting = false;

	// The connections that Connected was raised for, and Disconnected was not. invalidConnection marks a free entry. Only the host task uses it.
	ConnectionHandle reportedConnections[maxConnections] = {};

	// One slot per GATT client operation in flight. A slot is taken in the application task and completed in the host task, under the lock.
	ClientOperation clientOperations[maxClientOperations] = {};

	// The subscriptions of remote characteristics. Written in both tasks, under the lock.
	RemoteSubscription remoteSubscriptions[maxRemoteSubscriptions] = {};

	// One notification flattened for its callback. Only the host task writes it.
	uint8 notificationBytes[maxValueSize] = {};


public:
	BleAdapterESP() = default;

	BleAdapterESP(const BleAdapterESP&) = delete;
	BleAdapterESP& operator=(const BleAdapterESP&) = delete;

	// The NimBLE callbacks hold this adapter, so an initialized one is torn down before the instance is cleared.
	~BleAdapterESP() {
		if (peripheryState == PeripheryState::initialized) {
			Deinitialization();
		}

		if (instance == this) {
			instance = nullptr;
		}
	}


	// The radio cannot be reconfigured once started, so the stored parameters are left as the radio uses them.
	ResultStatus SetParameters(Parameters val) override {
		if (started) {
			return ResultStatus::busy;
		}

		return BleAdapter::SetParameters(val);
	}


	// Not supported in this version: see the note on the class.
	ResultStatus Stop() override {
		return ResultStatus::notSupported;
	}


	ResultStatus StartAdvertising(const AdvertisingConfig& config) override {
		if (peripheryState == PeripheryState::deinitialized || !started) {
			return ResultStatus::noInit;
		}

		if (config.intervalMinMs < minIntervalMs || config.intervalMaxMs > maxIntervalMs || config.intervalMinMs > config.intervalMaxMs) {
			return ResultStatus::invalidParameter;
		}

		// The legacy PDU has room for 31 bytes of advertising data and 31 bytes of scan response data. Checked before the stack
		// is touched, so a refused start leaves the previous data in place.
		if (config.advertisingData.size() > maxLegacyDataSize || config.scanResponseData.size() > maxLegacyDataSize) {
			return ResultStatus::invalidParameter;
		}

		ResultStatus status = config.advertisingData.empty() ? SetAdvertisingFields(config) : SetRawAdvertisingData(config);
		if (status != ResultStatus::ok) {
			return status;
		}

		ble_gap_adv_params params = {};
		params.conn_mode = config.connectable ? BLE_GAP_CONN_MODE_UND : BLE_GAP_CONN_MODE_NON;
		params.disc_mode = BLE_GAP_DISC_MODE_GEN;
		params.itvl_min = MsToUnits(config.intervalMinMs);
		params.itvl_max = MsToUnits(config.intervalMaxMs);

		int rc = ble_gap_adv_start(ownAddressType, nullptr, Duration(config.durationMs), &params, OnGapEvent, this);
		return MapError(rc);
	}


	ResultStatus StopAdvertising() override {
		if (peripheryState == PeripheryState::deinitialized || !started) {
			return ResultStatus::noInit;
		}

		if (ble_gap_adv_active() == 0) {
			return ResultStatus::ok;
		}

		return MapError(ble_gap_adv_stop());
	}


	ResultStatus Notify(Characteristic& characteristic) override {
		if (peripheryState == PeripheryState::deinitialized || !started) {
			return ResultStatus::noInit;
		}

		if (characteristic.valueHandle == 0) {
			return ResultStatus::notExist;
		}

		uint16 length = characteristic.GetLength();
		if (length > maxValueSize) {
			return ResultStatus::outOfRange;
		}

		Subscription targets[maxSubscriptions] = {};
		uint8 targetCount = CopySubscriptions(characteristic.valueHandle, targets);
		if (targetCount == 0) {
			return ResultStatus::ok;
		}

		// One copy for every peer, so they all get the same bytes. NimBLE reads from the copy only after this returns.
		uint8 snapshot[maxValueSize] = {};
		if (length > 0) {
			std::memcpy(snapshot, characteristic.GetValue(), length);
		}

		// Every peer is tried. The first failure is returned, so one failing peer does not stop the others.
		ResultStatus result = ResultStatus::ok;
		for (uint8 i = 0; i < targetCount; i++) {
			ResultStatus status = SendTo(targets[i], snapshot, length);
			if (status != ResultStatus::ok && result == ResultStatus::ok) {
				result = status;
			}
		}

		return result;
	}


	ResultStatus Disconnect(ConnectionHandle connection) override {
		if (peripheryState == PeripheryState::deinitialized || !started) {
			return ResultStatus::noInit;
		}

		return MapError(ble_gap_terminate(connection, BLE_ERR_REM_USER_CONN_TERM));
	}


	Result<int8> GetRssi(ConnectionHandle connection) override {
		if (peripheryState == PeripheryState::deinitialized || !started) {
			return ResultStatus::noInit;
		}

		int8 rssi = 0;
		int rc = ble_gap_conn_rssi(connection, &rssi);
		if (rc != 0) {
			return MapError(rc);
		}

		return rssi;
	}


	Result<uint16> GetMtu(ConnectionHandle connection) override {
		if (peripheryState == PeripheryState::deinitialized || !started) {
			return ResultStatus::noInit;
		}

		uint16 mtu = ble_att_mtu(connection);
		if (mtu == 0) {
			return ResultStatus::noConnection;
		}

		return mtu;
	}


	Result<Address> GetAddress() override {
		if (peripheryState == PeripheryState::deinitialized || !started) {
			return ResultStatus::noInit;
		}

		// The own address types 0 and 1 are the same values as the identity address types.
		uint8 identityType = (ownAddressType == BLE_OWN_ADDR_RANDOM) ? BLE_ADDR_RANDOM : BLE_ADDR_PUBLIC;
		uint8 value[MacAddress::size] = {};
		int rc = ble_hs_id_copy_addr(identityType, value, nullptr);
		if (rc != 0) {
			return MapError(rc);
		}

		Address result;
		result.address = ToMacAddress(value);
		result.type = (identityType == BLE_ADDR_RANDOM) ? AddressType::Random : AddressType::Public;
		return result;
	}


	Result<Address> GetPeerAddress(ConnectionHandle connection) override {
		if (peripheryState == PeripheryState::deinitialized || !started) {
			return ResultStatus::noInit;
		}

		ble_gap_conn_desc desc = {};
		int rc = ble_gap_conn_find(connection, &desc);
		if (rc != 0) {
			return MapError(rc);
		}

		return ToAddress(desc.peer_id_addr);
	}


	Result<Security> GetSecurity(ConnectionHandle connection) override {
		if (peripheryState == PeripheryState::deinitialized || !started) {
			return ResultStatus::noInit;
		}

		ble_gap_conn_desc desc = {};
		int rc = ble_gap_conn_find(connection, &desc);
		if (rc != 0) {
			return MapError(rc);
		}

		if (!desc.sec_state.encrypted) {
			return Security::Open;
		}

		return desc.sec_state.authenticated ? Security::Authenticated : Security::Encrypted;
	}


	// Scanning uses the own address type of the started radio. Only one scan runs at a time.
	ResultStatus StartScan(const ScanConfig& config, Callback::Function<void(const ScanResult& result)> onResult) override {
		if (peripheryState == PeripheryState::deinitialized || !started) {
			return ResultStatus::noInit;
		}

		if (onResult == nullptr) {
			return ResultStatus::invalidParameter;
		}

		if (config.intervalMs == 0 || config.windowMs == 0 || config.windowMs > config.intervalMs || config.intervalMs > maxIntervalMs) {
			return ResultStatus::invalidParameter;
		}

		if (ble_gap_disc_active() != 0) {
			return ResultStatus::busy;
		}

		ble_gap_disc_params params = {};
		params.itvl = MsToUnits(config.intervalMs);
		params.window = MsToUnits(config.windowMs);
		params.passive = config.active ? 0 : 1;
		params.filter_duplicates = config.filterDuplicates ? 1 : 0;

		// Set before the scan starts: reports can arrive in the host task before ble_gap_disc() returns.
		scanCallback = onResult;
		int rc = ble_gap_disc(ownAddressType, Duration(config.durationMs), &params, OnGapEvent, this);
		if (rc != 0) {
			scanCallback = nullptr;
		}

		return MapError(rc);
	}


	ResultStatus StopScan() override {
		if (peripheryState == PeripheryState::deinitialized || !started) {
			return ResultStatus::noInit;
		}

		if (ble_gap_disc_active() == 0) {
			return ResultStatus::ok;
		}

		return MapError(ble_gap_disc_cancel());
	}


	// The controller takes eight levels, -12 to +9 dBm. The highest level not above the request is used, so a request
	// above +9 dBm selects +9 dBm, and a request below -12 dBm is out of range.
	ResultStatus SetTxPower(int8 dBm) override {
		if (peripheryState == PeripheryState::deinitialized || !started) {
			return ResultStatus::noInit;
		}

		int8 selected = -1;
		for (uint8 i = 0; i < 8; i++) {
			if (txPowerDbm[i] <= dBm) {
				selected = static_cast<int8>(i);
			}
		}

		if (selected < 0) {
			return ResultStatus::outOfRange;
		}

		esp_err_t result = esp_ble_tx_power_set(ESP_BLE_PWR_TYPE_DEFAULT, static_cast<esp_power_level_t>(selected));
		return (result == ESP_OK) ? ResultStatus::ok : ResultStatus::error;
	}


	// The connection attempt uses the own address type of the started radio, and the connection inherits OnGapEvent, as an advertised
	// connection does. An attempt that the timeout ends reports BLE_HS_ETIMEOUT (ble_gap.c:1165), and a cancelled one BLE_HS_EAPP
	// (ble_gap.c:1158-1170). Both come as BLE_GAP_EVENT_CONNECT, and HandleGapEvent() maps them to ConnectFailed and ConnectCancelled.
	ResultStatus Connect(const Address& peer, const ConnectConfig& config) override {
		if (!IsRunning()) {
			return ResultStatus::noInit;
		}

		if (config.timeoutMs == 0 || config.timeoutMs > maxConnectTimeoutMs) {
			return ResultStatus::invalidParameter;
		}

		ble_addr_t address = ToNimbleAddress(peer);

		// Set before the call: the attempt can end in the host task before ble_gap_connect() returns.
		centralConnecting = true;

		// ble_gap_connect(): ble_gap.h:3195-3196. A null parameter set takes the stack's defaults.
		int rc = ble_gap_connect(ownAddressType, &address, static_cast<int32_t>(config.timeoutMs), nullptr, OnGapEvent, this);
		if (rc != 0) {
			centralConnecting = false;
		}

		return MapError(rc);
	}


	// ble_gap_conn_active(): ble_gap.h:3377. ble_gap_conn_cancel(): ble_gap.h:3369.
	ResultStatus CancelConnect() override {
		if (!IsRunning()) {
			return ResultStatus::noInit;
		}

		if (ble_gap_conn_active() == 0) {
			return ResultStatus::ok;
		}

		return MapError(ble_gap_conn_cancel());
	}


	// ble_gattc_disc_all_svcs(): ble_gatt.h:570-571. The services are reported to OnDiscoverService.
	ResultStatus DiscoverServices(ConnectionHandle connection, std::span<RemoteService> services, CountCallback onComplete) override {
		if (!IsRunning()) {
			return ResultStatus::noInit;
		}

		if (onComplete == nullptr) {
			return ResultStatus::invalidParameter;
		}

		ClientOperation *operation = AcquireOperation(connection, ClientOperationKind::DiscoverServices);
		if (operation == nullptr) {
			return ResultStatus::busy;
		}

		operation->services = services;
		operation->countCallback = onComplete;
		return StartOperation(*operation, ble_gattc_disc_all_svcs(connection, OnDiscoverService, operation));
	}


	// ble_gattc_disc_svc_by_uuid(): ble_gatt.h:586-587. The UUID is copied into the slot, which NimBLE reads during the procedure.
	ResultStatus DiscoverService(ConnectionHandle connection, const Uuid& uuid, std::span<RemoteService> services, CountCallback onComplete) override {
		if (!IsRunning()) {
			return ResultStatus::noInit;
		}

		if (onComplete == nullptr || !uuid.IsValid()) {
			return ResultStatus::invalidParameter;
		}

		ClientOperation *operation = AcquireOperation(connection, ClientOperationKind::DiscoverServices);
		if (operation == nullptr) {
			return ResultStatus::busy;
		}

		StoreUuid(uuid, operation->uuid);
		operation->services = services;
		operation->countCallback = onComplete;
		return StartOperation(*operation, ble_gattc_disc_svc_by_uuid(connection, &operation->uuid.u, OnDiscoverService, operation));
	}


	// ble_gattc_disc_all_chrs(): ble_gatt.h:630-633, over the service's handle range. Each characteristic's endHandle is set to the
	// handle before the next characteristic, and the last one to the end of the service.
	ResultStatus DiscoverCharacteristics(ConnectionHandle connection, const RemoteService& service, std::span<RemoteCharacteristic> characteristics, CountCallback onComplete) override {
		if (!IsRunning()) {
			return ResultStatus::noInit;
		}

		if (onComplete == nullptr || service.startHandle == 0 || service.endHandle < service.startHandle) {
			return ResultStatus::invalidParameter;
		}

		ClientOperation *operation = AcquireOperation(connection, ClientOperationKind::DiscoverCharacteristics);
		if (operation == nullptr) {
			return ResultStatus::busy;
		}

		operation->characteristics = characteristics;
		operation->serviceEndHandle = service.endHandle;
		operation->countCallback = onComplete;
		return StartOperation(*operation, ble_gattc_disc_all_chrs(connection, service.startHandle, service.endHandle, OnDiscoverCharacteristic, operation));
	}


	// ble_gattc_disc_all_dscs(): ble_gatt.h:657-674. It takes the handle of the value and begins the search at the handle after it
	// (ble_gattc.c:2986), up to the characteristic's endHandle. A value that is the last handle of its range has no descriptors, and the
	// call returns notExist: NimBLE would refuse the empty range.
	ResultStatus DiscoverDescriptors(ConnectionHandle connection, RemoteCharacteristic& characteristic, std::span<RemoteDescriptor> descriptors, CountCallback onComplete) override {
		if (!IsRunning()) {
			return ResultStatus::noInit;
		}

		if (onComplete == nullptr || characteristic.valueHandle == 0 || characteristic.endHandle == 0) {
			return ResultStatus::invalidParameter;
		}

		if (characteristic.valueHandle >= characteristic.endHandle) {
			return ResultStatus::notExist;
		}

		ClientOperation *operation = AcquireOperation(connection, ClientOperationKind::DiscoverDescriptors);
		if (operation == nullptr) {
			return ResultStatus::busy;
		}

		characteristic.clientConfigurationHandle = 0;
		operation->descriptors = descriptors;
		operation->characteristic = &characteristic;
		operation->countCallback = onComplete;
		return StartOperation(*operation, ble_gattc_disc_all_dscs(connection, characteristic.valueHandle, characteristic.endHandle, OnDiscoverDescriptor, operation));
	}


	// ble_gattc_read_long(): ble_gatt.h:714-730. One response carries at most the MTU less one byte, so a longer value comes in several, and
	// each part is copied into the buffer in the callback, before its mbuf is freed.
	ResultStatus ReadCharacteristic(ConnectionHandle connection, const RemoteCharacteristic& characteristic, std::span<uint8> buffer, CountCallback onComplete) override {
		if (!IsRunning()) {
			return ResultStatus::noInit;
		}

		if (onComplete == nullptr || characteristic.valueHandle == 0) {
			return ResultStatus::invalidParameter;
		}

		if (!characteristic.properties.read) {
			return ResultStatus::notSupported;
		}

		ClientOperation *operation = AcquireOperation(connection, ClientOperationKind::Read);
		if (operation == nullptr) {
			return ResultStatus::busy;
		}

		operation->readBuffer = buffer;
		operation->countCallback = onComplete;
		return StartOperation(*operation, ble_gattc_read_long(connection, characteristic.valueHandle, 0, OnReadPart, operation));
	}


	// ble_gattc_write_flat(): ble_gatt.h:836-839. It copies the value into an mbuf before it returns (ble_gattc.c:4547), so the span
	// only has to live for the call. The write completes with the peer's response (ble_gattc.c:6087).
	ResultStatus WriteCharacteristic(ConnectionHandle connection, const RemoteCharacteristic& characteristic, std::span<const uint8> value, CompletionCallback onComplete) override {
		if (!IsRunning()) {
			return ResultStatus::noInit;
		}

		if (onComplete == nullptr || characteristic.valueHandle == 0) {
			return ResultStatus::invalidParameter;
		}

		if (!characteristic.properties.write) {
			return ResultStatus::notSupported;
		}

		if (value.size() > maxValueSize) {
			return ResultStatus::outOfRange;
		}

		ClientOperation *operation = AcquireOperation(connection, ClientOperationKind::Write);
		if (operation == nullptr) {
			return ResultStatus::busy;
		}

		operation->completionCallback = onComplete;
		return StartOperation(*operation, ble_gattc_write_flat(connection, characteristic.valueHandle, value.data(), static_cast<uint16>(value.size()), OnAttribute, operation));
	}


	// ble_gattc_write_no_rsp_flat(): ble_gatt.h:782-783. There is no peer response, so no slot is taken.
	ResultStatus WriteCharacteristicWithoutResponse(ConnectionHandle connection, const RemoteCharacteristic& characteristic, std::span<const uint8> value) override {
		if (!IsRunning()) {
			return ResultStatus::noInit;
		}

		if (characteristic.valueHandle == 0) {
			return ResultStatus::invalidParameter;
		}

		if (!characteristic.properties.writeWithoutResponse) {
			return ResultStatus::notSupported;
		}

		if (value.size() > maxValueSize) {
			return ResultStatus::outOfRange;
		}

		return MapError(ble_gattc_write_no_rsp_flat(connection, characteristic.valueHandle, value.data(), static_cast<uint16>(value.size())));
	}


	// The Client Characteristic Configuration is written with ble_gattc_write_flat() (ble_gatt.h:836-839): 0x0001 starts notifications and
	// 0x0002 indications. The subscription is registered before the write, and dropped again if the write fails.
	ResultStatus Subscribe(ConnectionHandle connection, RemoteCharacteristic& characteristic, bool indicate, CompletionCallback onComplete) override {
		return WriteConfiguration(connection, characteristic, static_cast<uint8>(indicate ? cccdIndicate : cccdNotify), onComplete, ClientOperationKind::Subscribe);
	}


	// Writes 0x0000 to the configuration. The registration is dropped when the call completes, whatever its status.
	ResultStatus Unsubscribe(ConnectionHandle connection, RemoteCharacteristic& characteristic, CompletionCallback onComplete) override {
		return WriteConfiguration(connection, characteristic, cccdNone, onComplete, ClientOperationKind::Unsubscribe);
	}


	// Stops the radio. nimble_port_stop() stops the host, as the ESP-IDF memory_release sample does (nimble_port_stop() in
	// nimble_port.c, and bt_stack_deinit() in test_app_main.c). The sample does not wait for the host task to leave
	// nimble_port_run(), so this port waits for it before nimble_port_deinit() takes the controller down. The subscriptions,
	// the scan callback and the sync flag are cleared, since no host task uses them any more. A failing step returns its
	// status with nothing changed.
	ResultStatus Deinitialization() override {
		ResultStatus status = BeforeDeinitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		status = ReleaseStack();
		if (status != ResultStatus::ok) {
			return status;
		}

		started = false;
		hostSynced = false;
		scanCallback = nullptr;

		System::CriticalSection(true);
		subscriptionCount = 0;
		refusedSubscriptions = 0;

		// The host has stopped, so no completion runs. The operations that were in flight are dropped without their callbacks.
		for (ClientOperation& operation : clientOperations) {
			operation = ClientOperation();
		}

		for (RemoteSubscription& remote : remoteSubscriptions) {
			remote = RemoteSubscription();
		}

		centralConnecting = false;
		System::CriticalSection(false);

		peripheryState = PeripheryState::deinitialized;
		return AfterDeinitialization();
	}


protected:
	ResultStatus Initialization() override {
		ResultStatus status = BeforeInitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		if (started) {
			return ResultStatus::busy;
		}

		// Only memory is touched here, so a table that is too large is refused before the radio is initialised.
		status = BuildGattTable();
		if (status != ResultStatus::ok) {
			return status;
		}

		// NVS only speeds up radio calibration at boot. It is never erased here, same as in the Wi-Fi port.
		nvs_flash_init();

		std::fill(std::begin(reportedConnections), std::end(reportedConnections), invalidConnection);

		// The reset, sync and exit callbacks reach the adapter through instance, and they run only while the stack does.
		instance = this;
		if (nimble_port_init() != ESP_OK) {
			instance = nullptr;
			return ResultStatus::error;
		}

		stackInitialized = true;
		status = StartHost();
		if (status != ResultStatus::ok) {
			// The start's own status is returned. The release is not reported, because the caller needs the failed step.
			ReleaseStack();
			return status;
		}

		started = true;
		return AfterInitialization();
	}


private:
	// Builds the advertising fields from the config and sends them. The name goes into the scan response when it does not fit into
	// the advertisement. A raw scan response replaces the one that is built here.
	ResultStatus SetAdvertisingFields(const AdvertisingConfig& config) {
		if (config.serviceUuidCount > maxAdvertisedUuids) {
			return ResultStatus::outOfRange;
		}

		if (config.serviceUuidCount > 0 && config.serviceUuids == nullptr) {
			return ResultStatus::invalidParameter;
		}

		if (config.manufacturerDataSize > 0 && config.manufacturerData == nullptr) {
			return ResultStatus::invalidParameter;
		}

		// NimBLE copies the fields into its own buffer, so these arrays only need to live through the calls below.
		ble_uuid16_t uuids16[maxAdvertisedUuids] = {};
		ble_uuid128_t uuids128[maxAdvertisedUuids] = {};
		ble_hs_adv_fields fields = {};
		fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;

		for (uint8 i = 0; i < config.serviceUuidCount; i++) {
			const Uuid& uuid = config.serviceUuids[i];
			if (uuid.size == 2) {
				uuids16[fields.num_uuids16] = ToNimble16(uuid);
				fields.num_uuids16++;
			} else if (uuid.size == Uuid::maxSize) {
				uuids128[fields.num_uuids128] = ToNimble128(uuid);
				fields.num_uuids128++;
			} else {
				return ResultStatus::invalidParameter;
			}
		}

		fields.uuids16 = uuids16;
		fields.uuids16_is_complete = 1;
		fields.uuids128 = uuids128;
		fields.uuids128_is_complete = 1;
		fields.mfg_data = config.manufacturerData;
		fields.mfg_data_len = config.manufacturerDataSize;

		// The name goes into the advertisement when it fits, otherwise into the scan response.
		bool nameRequested = config.includeName && parameters.deviceName != nullptr;
		size_t nameLength = nameRequested ? std::strlen(parameters.deviceName) : 0;
		if (nameLength > 0xFF) {
			return ResultStatus::invalidParameter;
		}

		uint8 nameSize = static_cast<uint8>(nameLength);
		if (nameRequested) {
			fields.name = reinterpret_cast<const uint8 *>(parameters.deviceName);
			fields.name_len = nameSize;
			fields.name_is_complete = 1;
		}

		ble_hs_adv_fields response = {};
		int rc = ble_gap_adv_set_fields(&fields);
		if (rc == BLE_HS_EMSGSIZE && nameRequested) {
			fields.name = nullptr;
			fields.name_len = 0;
			fields.name_is_complete = 0;
			rc = ble_gap_adv_set_fields(&fields);

			response.name = reinterpret_cast<const uint8 *>(parameters.deviceName);
			response.name_len = nameSize;
			response.name_is_complete = 1;
		}

		if (rc == 0) {
			rc = config.scanResponseData.empty() ? ble_gap_adv_rsp_set_fields(&response) : SetScanResponseData(config.scanResponseData);
		}

		return MapError(rc);
	}


	// The raw advertising data is sent as given. The scan response is always set, even when empty, so a response that an earlier
	// start left is cleared and no scan response goes out (ble_gap_adv_rsp_set_data() takes a NULL buffer with length 0,
	// ble_gap.c:4024-4031).
	ResultStatus SetRawAdvertisingData(const AdvertisingConfig& config) {
		int rc = ble_gap_adv_set_data(config.advertisingData.data(), static_cast<int>(config.advertisingData.size()));
		if (rc == 0) {
			rc = SetScanResponseData(config.scanResponseData);
		}

		return MapError(rc);
	}


	// The scan response bytes, as given. ble_gap.h:2217 and ble_gap.h:2228 take the data and its length.
	static int SetScanResponseData(std::span<const uint8> data) {
		return ble_gap_adv_rsp_set_data(data.data(), static_cast<int>(data.size()));
	}


	// Configures the host, registers the GATT table, starts the host task and waits for the host to sync. Each failing step
	// returns its status, and Initialization() releases the stack.
	ResultStatus StartHost() {
		ble_hs_cfg.reset_cb = OnReset;
		ble_hs_cfg.sync_cb = OnSync;
		ble_hs_cfg.store_status_cb = ble_store_util_status_rr;
		ble_hs_cfg.sm_io_cap = CastIoCapability(parameters.ioCapability);
		ble_hs_cfg.sm_bonding = parameters.bonding;
		ble_hs_cfg.sm_mitm = parameters.mitm;
		ble_hs_cfg.sm_sc = parameters.secureConnections;

		// With bonding, both sides give their encryption and identity keys, as ESP-IDF's HID device example does
		// (esp_hid_device/main/esp_hid_gap.c:800-801). The identity key lets a peer with a private address be recognised when it
		// reconnects. The values are assigned, so a restart without bonding does not keep the last run's keys.
		const uint8_t keyDistribution = parameters.bonding
			? static_cast<uint8_t>(BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID)
			: static_cast<uint8_t>(0);
		ble_hs_cfg.sm_our_key_dist = keyDistribution;
		ble_hs_cfg.sm_their_key_dist = keyDistribution;

		// The pairing checks the store's room for a new bond first (ble_sm_chk_store_overflow() in ble_sm.c), and with no store the
		// read fails (ble_store_read() in ble_store.c), so every pairing was refused with "unspecified reason". The bleprph example
		// installs the store at this point too (bleprph/main/main.c:614).
		ble_store_config_init();

		ble_svc_gap_init();
		ble_svc_gatt_init();

		int rc = ble_gatts_count_cfg(serviceDefs);
		if (rc == 0) {
			rc = ble_gatts_add_svcs(serviceDefs);
		}

		if (rc != 0) {
			return MapError(rc);
		}

		if (parameters.deviceName != nullptr) {
			rc = ble_svc_gap_device_name_set(parameters.deviceName);
			if (rc != 0) {
				return MapError(rc);
			}
		}

		rc = ble_svc_gap_device_appearance_set(parameters.appearance);
		if (rc != 0) {
			return MapError(rc);
		}

		// The flags are cleared before the task exists, so a start after a release does not see the last run's values.
		hostSynced = false;
		hostExited = false;
		hostTaskCreated = true;
		nimble_port_freertos_init(HostTask);

		uint64 start = System::GetMs();
		while (!hostSynced) {
			if (Ticks::Elapsed(System::GetMs(), start, static_cast<uint64>(hostSyncTimeoutMs))) {
				return ResultStatus::timeout;
			}

			System::DelayMs(10);
		}

		rc = ble_hs_id_infer_auto(0, &ownAddressType);
		if (rc != 0) {
			return MapError(rc);
		}

		return ResultStatus::ok;
	}


	// Undoes what the start did after nimble_port_init(): the host is stopped and its task is waited for when the task was
	// created, then the controller and the host are deinitialized. nimble_port_stop() waits for the host task to service the
	// stop event (nimble_port_stop() in nimble_port.c), so it is not called when no task exists. A failing step returns its
	// status, and a later call continues from that step.
	ResultStatus ReleaseStack() {
		if (!stackInitialized) {
			return ResultStatus::ok;
		}

		if (hostTaskCreated) {
			ResultStatus status = MapError(nimble_port_stop());
			if (status != ResultStatus::ok) {
				return status;
			}

			status = WaitForHostExit();
			if (status != ResultStatus::ok) {
				return status;
			}

			hostTaskCreated = false;
		}

		if (nimble_port_deinit() != ESP_OK) {
			return ResultStatus::error;
		}

		stackInitialized = false;
		if (instance == this) {
			instance = nullptr;
		}
		return ResultStatus::ok;
	}


	// The host task sets hostExited after nimble_port_run() returns, so the wait is bounded: a task that does not leave in time
	// makes the caller return timeout, and nothing is deinitialized.
	ResultStatus WaitForHostExit() {
		uint64 start = System::GetMs();
		while (!hostExited) {
			if (Ticks::Elapsed(System::GetMs(), start, static_cast<uint64>(hostExitTimeoutMs))) {
				return ResultStatus::timeout;
			}

			System::DelayMs(10);
		}

		return ResultStatus::ok;
	}


	// Fills the NimBLE tables from the registered services. Each service's characteristics end with a zero entry, and so does each
	// characteristic's descriptor list; those are the NimBLE terminators.
	//
	// The limits are checked against the real counts, never against the slots, because a terminator moves a slot without adding an
	// entry. Every array is large enough, terminators included, by this argument:
	//   - real services are below maxServices, so serviceDefs (maxServices + 1) holds them and the terminator of the table;
	//   - real characteristics are below maxCharacteristics, and one terminator follows each service, so the characteristic slots
	//     stay below maxCharacteristics + maxServices, the size of characteristicDefs;
	//   - real descriptors are below maxDescriptors, and one terminator follows each characteristic that has descriptors, so there
	//     are at most maxCharacteristics of them, and the descriptor slots stay below maxDescriptors + maxCharacteristics;
	//   - the uuids take one entry per real service, characteristic and descriptor, below maxServices + maxCharacteristics +
	//     maxDescriptors.
	// Each write comes after its check, so no write reaches past its array.
	ResultStatus BuildGattTable() {
		// The sizes the argument above relies on, measured from the declared types. std::size(member) would read this, which GCC 14
		// (the ESP-IDF 5.5 toolchain) refuses in a constant expression.
		static_assert(std::extent_v<decltype(serviceDefs)> >= maxServices + 1, "serviceDefs holds the services and the terminator");
		static_assert(std::extent_v<decltype(characteristicDefs)> >= maxCharacteristics + maxServices, "characteristicDefs holds the characteristics and their terminators");
		static_assert(std::extent_v<decltype(descriptorDefs)> >= maxDescriptors + maxCharacteristics, "descriptorDefs holds the descriptors and their terminators");
		static_assert(std::extent_v<decltype(uuids)> >= maxServices + maxCharacteristics + maxDescriptors, "uuids holds one entry per real service, characteristic and descriptor");

		TableCounts counts;

		for (Service *service = services; service != nullptr; service = service->next) {
			if (counts.services >= maxServices) {
				return ResultStatus::outOfRange;
			}

			ResultStatus status = StoreUuid(service->uuid, uuids[counts.uuids]);
			if (status != ResultStatus::ok) {
				return status;
			}

			ble_gatt_svc_def& definition = serviceDefs[counts.services];
			definition.type = BLE_GATT_SVC_TYPE_PRIMARY;
			definition.uuid = &uuids[counts.uuids].u;
			definition.includes = nullptr;
			definition.characteristics = &characteristicDefs[counts.characteristicSlots];
			counts.uuids++;

			for (Characteristic *characteristic = service->characteristics; characteristic != nullptr; characteristic = characteristic->next) {
				if (counts.characteristics >= maxCharacteristics) {
					return ResultStatus::outOfRange;
				}

				// A read-only value has no storage that a remote write could land in, so the write flags are refused here rather than
				// given to NimBLE, which would then write into nothing.
				if (characteristic->IsConstant() && (characteristic->properties.write || characteristic->properties.writeWithoutResponse)) {
					return ResultStatus::invalidParameter;
				}

				status = StoreUuid(characteristic->uuid, uuids[counts.uuids]);
				if (status != ResultStatus::ok) {
					return status;
				}

				ble_gatt_chr_def& chr = characteristicDefs[counts.characteristicSlots];
				chr.uuid = &uuids[counts.uuids].u;
				chr.access_cb = OnGattAccess;
				chr.arg = characteristic;
				chr.flags = CastFlags(*characteristic);
				chr.min_key_size = 0;
				chr.val_handle = &characteristic->valueHandle;
				chr.descriptors = nullptr;
				chr.cpfd = nullptr;
				counts.uuids++;

				status = BuildDescriptors(*characteristic, chr, counts);
				if (status != ResultStatus::ok) {
					return status;
				}

				counts.characteristics++;
				counts.characteristicSlots++;
			}

			characteristicDefs[counts.characteristicSlots] = ble_gatt_chr_def{};
			counts.characteristicSlots++;
			counts.services++;
		}

		serviceDefs[counts.services] = ble_gatt_svc_def{};
		return ResultStatus::ok;
	}


	// Fills the descriptor list of one characteristic, which ends with a zero entry (ble_gatts.c:1241 walks it up to that entry).
	// A characteristic without descriptors keeps the NULL pointer. The stack owns 0x2902: notify and indicate add it themselves, so
	// a second one is refused here, and the access callback is required for each entry (ble_gatts.c:741-754).
	ResultStatus BuildDescriptors(Characteristic& characteristic, ble_gatt_chr_def& chr, TableCounts& counts) {
		if (characteristic.descriptors == nullptr) {
			return ResultStatus::ok;
		}

		chr.descriptors = &descriptorDefs[counts.descriptorSlots];
		for (Descriptor *descriptor = characteristic.descriptors; descriptor != nullptr; descriptor = descriptor->next) {
			if (counts.descriptors >= maxDescriptors) {
				return ResultStatus::outOfRange;
			}

			if (descriptor->uuid == Uuid(clientCharacteristicConfigurationUuid)) {
				return ResultStatus::invalidParameter;
			}

			// The same reason as for the characteristic write flags: a read-only value has no storage for a write.
			if (descriptor->IsConstant() && descriptor->permissions.write) {
				return ResultStatus::invalidParameter;
			}

			ResultStatus status = StoreUuid(descriptor->uuid, uuids[counts.uuids]);
			if (status != ResultStatus::ok) {
				return status;
			}

			ble_gatt_dsc_def& definition = descriptorDefs[counts.descriptorSlots];
			definition.uuid = &uuids[counts.uuids].u;
			definition.att_flags = CastAttFlags(*descriptor);
			definition.min_key_size = 0;
			definition.access_cb = OnGattAccess;
			definition.arg = descriptor;
			counts.uuids++;
			counts.descriptors++;
			counts.descriptorSlots++;
		}

		// The zero entry ends the list. Its slot is below maxDescriptors + maxCharacteristics: at most maxCharacteristics characteristics
		// have a list, and the slots hold the real descriptors plus one terminator per list before this one.
		descriptorDefs[counts.descriptorSlots] = ble_gatt_dsc_def{};
		counts.descriptorSlots++;
		return ResultStatus::ok;
	}


	// Called in the NimBLE host task. The argument is the Characteristic of a characteristic operation, and the Descriptor of a
	// descriptor operation: the operation says which one (ble_gatt.h:111-120).
	static int OnGattAccess(uint16 connection, uint16 attribute, ble_gatt_access_ctxt *context, void *argument) {
		(void)attribute;

		switch (context->op) {
			case BLE_GATT_ACCESS_OP_READ_CHR: {
				Characteristic *characteristic = static_cast<Characteristic *>(argument);
				return HandleRead(connection, *characteristic, characteristic->onRead, context->om);
			}

			case BLE_GATT_ACCESS_OP_WRITE_CHR: {
				Characteristic *characteristic = static_cast<Characteristic *>(argument);
				return HandleWrite(connection, *characteristic, characteristic->onWrite, context->om);
			}

			case BLE_GATT_ACCESS_OP_READ_DSC: {
				Descriptor *descriptor = static_cast<Descriptor *>(argument);
				return HandleRead(connection, *descriptor, descriptor->onRead, context->om);
			}

			case BLE_GATT_ACCESS_OP_WRITE_DSC: {
				Descriptor *descriptor = static_cast<Descriptor *>(argument);
				return HandleWrite(connection, *descriptor, descriptor->onWrite, context->om);
			}

			default:
				return BLE_ATT_ERR_UNLIKELY;
		}
	}


	// Serves a read of a characteristic or a descriptor. The callback runs first, so it can refresh the value.
	static int HandleRead(ConnectionHandle connection, AttributeValue& value, Callback::Function<void(ConnectionHandle connection)>& onRead, struct os_mbuf *data) {
		if (onRead != nullptr) {
			onRead(connection);
		}

		if (os_mbuf_append(data, value.GetValue(), value.GetLength()) != 0) {
			return BLE_ATT_ERR_INSUFFICIENT_RES;
		}

		return 0;
	}


	// Stores a remote write of a characteristic or a descriptor in its storage, then runs the callback.
	static int HandleWrite(ConnectionHandle connection, AttributeValue& value, Callback::Function<void(ConnectionHandle connection)>& onWrite, struct os_mbuf *data) {
		if (OS_MBUF_PKTLEN(data) > value.GetCapacity()) {
			return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
		}

		uint16 length = 0;
		if (ble_hs_mbuf_to_flat(data, value.GetStorage(), value.GetCapacity(), &length) != 0) {
			return BLE_ATT_ERR_UNLIKELY;
		}

		value.SetLength(length);
		if (onWrite != nullptr) {
			onWrite(connection);
		}

		return 0;
	}


	// Called in the NimBLE host task for every GAP event of the advertising, the scan and their connections.
	static int OnGapEvent(struct ble_gap_event *event, void *argument) {
		return static_cast<BleAdapterESP *>(argument)->HandleGapEvent(event);
	}


	// A connect event with a failure is the end of a central attempt when one is pending, and the end of an advertised connection
	// otherwise. A successful connect ends the pending state: a peripheral connection that completes at the same time is
	// reported as Connected and ends it too, because NimBLE gives both roles the same callback.
	int HandleGapEvent(struct ble_gap_event *event) {
		switch (event->type) {
			case BLE_GAP_EVENT_CONNECT:
				if (event->connect.status == 0) {
					centralConnecting = false;
					ReplaceReportedConnection(invalidConnection, event->connect.conn_handle);
					RaiseEvent(Event::Connected, event->connect.conn_handle);
				} else if (centralConnecting) {
					centralConnecting = false;
					RaiseEvent((event->connect.status == BLE_HS_EAPP) ? Event::ConnectCancelled : Event::ConnectFailed, invalidConnection);
				} else {
					RaiseEvent(Event::AdvertisingStopped, invalidConnection);
				}
				return 0;

			case BLE_GAP_EVENT_DISCONNECT:
				RemoveConnection(event->disconnect.conn.conn_handle);
				if (ReplaceReportedConnection(event->disconnect.conn.conn_handle, invalidConnection)) {
					RaiseEvent(Event::Disconnected, event->disconnect.conn.conn_handle);
				} else if (centralConnecting) {
					// NimBLE reports a connection of the central role only after the first exchange with the peer (ble_gap.c, ble_gap_rx_conn_complete).
					// One that ends before that, as a connection that fails to be established does, comes as a disconnect with no connect
					// before it (ble_gap_conn_broken), and there is no other event for the attempt.
					centralConnecting = false;
					RaiseEvent(Event::ConnectFailed, invalidConnection);
				}

				return 0;

			case BLE_GAP_EVENT_NOTIFY_RX:
				HandleNotification(event->notify_rx.conn_handle, event->notify_rx.attr_handle, event->notify_rx.om, event->notify_rx.indication != 0);
				return 0;

			case BLE_GAP_EVENT_ADV_COMPLETE:
				RaiseEvent(Event::AdvertisingStopped, invalidConnection);
				return 0;

			case BLE_GAP_EVENT_SUBSCRIBE:
				HandleSubscribe(event);
				return 0;

			case BLE_GAP_EVENT_MTU:
				RaiseEvent(Event::MtuChanged, event->mtu.conn_handle);
				return 0;

			case BLE_GAP_EVENT_ENC_CHANGE:
				RaiseEvent((event->enc_change.status == 0) ? Event::SecurityChanged : Event::PairingFailed, event->enc_change.conn_handle);
				return 0;

			case BLE_GAP_EVENT_PASSKEY_ACTION:
				HandlePasskey(event);
				return 0;

			case BLE_GAP_EVENT_REPEAT_PAIRING:
				return HandleRepeatPairing(event->repeat_pairing.conn_handle);

			case BLE_GAP_EVENT_DISC:
				ReportScanResult(event->disc);
				return 0;

			case BLE_GAP_EVENT_DISC_COMPLETE:
				scanCallback = nullptr;
				RaiseEvent(Event::ScanStopped, invalidConnection);
				return 0;

			default:
				return 0;
		}
	}


	// Puts to in the place of the first entry that is from. False when no entry is.
	bool ReplaceReportedConnection(ConnectionHandle from, ConnectionHandle to) {
		for (ConnectionHandle& reported : reportedConnections) {
			if (reported == from) {
				reported = to;
				return true;
			}
		}

		return false;
	}


	void HandleSubscribe(struct ble_gap_event *event) {
		StoreSubscription(event->subscribe.conn_handle, event->subscribe.attr_handle, event->subscribe.cur_notify != 0, event->subscribe.cur_indicate != 0);

		Characteristic *characteristic = FindCharacteristic(event->subscribe.attr_handle);
		if (characteristic != nullptr && characteristic->onSubscribe != nullptr) {
			characteristic->onSubscribe(event->subscribe.conn_handle, event->subscribe.cur_notify != 0, event->subscribe.cur_indicate != 0);
		}
	}


	// Copies the entries of one value handle out of the table, so that the NimBLE calls run without the lock.
	uint8 CopySubscriptions(uint16 valueHandle, Subscription *targets) {
		uint8 count = 0;

		System::CriticalSection(true);
		for (uint8 i = 0; i < subscriptionCount; i++) {
			if (subscriptions[i].valueHandle == valueHandle) {
				targets[count] = subscriptions[i];
				count++;
			}
		}
		System::CriticalSection(false);

		return count;
	}


	// Builds a fresh mbuf for one peer. NimBLE consumes the mbuf on every path once it is handed over, so it is never
	// freed here after the call: notify at ble_gattc.c:5565-5573 (early exit at 5516-5519), indicate at
	// ble_gattc.c:6084-6089 and 6157-6166. A peer subscribed to both gets a notification, which has no
	// one-indication-at-a-time limit.
	static ResultStatus SendTo(const Subscription& target, const uint8 *value, uint16 length) {
		struct os_mbuf *om = ble_hs_mbuf_from_flat(value, length);
		if (om == nullptr) {
			return ResultStatus::outOfMemory;
		}

		int rc = 0;
		if (target.notify) {
			rc = ble_gatts_notify_custom(target.connection, target.valueHandle, om);
		} else {
			rc = ble_gatts_indicate_custom(target.connection, target.valueHandle, om);
		}

		return MapError(rc);
	}


	// Called in the NimBLE host task on every subscription change. With neither flag set, the entry is removed.
	void StoreSubscription(ConnectionHandle connection, uint16 valueHandle, bool notify, bool indicate) {
		System::CriticalSection(true);
		int index = FindSubscription(connection, valueHandle);
		if (!notify && !indicate) {
			if (index >= 0) {
				RemoveSubscription(static_cast<uint8>(index));
			}
		} else if (index >= 0) {
			subscriptions[index].notify = notify;
			subscriptions[index].indicate = indicate;
		} else if (subscriptionCount < maxSubscriptions) {
			subscriptions[subscriptionCount].connection = connection;
			subscriptions[subscriptionCount].valueHandle = valueHandle;
			subscriptions[subscriptionCount].notify = notify;
			subscriptions[subscriptionCount].indicate = indicate;
			subscriptionCount++;
		} else {
			refusedSubscriptions++;
		}
		System::CriticalSection(false);
	}


	// Called in the NimBLE host task when a connection ends. Its subscriptions go with it.
	void RemoveConnection(ConnectionHandle connection) {
		System::CriticalSection(true);
		uint8 index = 0;
		while (index < subscriptionCount) {
			if (subscriptions[index].connection == connection) {
				RemoveSubscription(index);
			} else {
				index++;
			}
		}

		for (RemoteSubscription& remote : remoteSubscriptions) {
			if (remote.inUse && remote.connection == connection) {
				remote = RemoteSubscription();
			}
		}

		System::CriticalSection(false);
	}


	// The caller holds the critical section. The last entry takes the place of the removed one.
	int FindSubscription(ConnectionHandle connection, uint16 valueHandle) {
		for (uint8 i = 0; i < subscriptionCount; i++) {
			if (subscriptions[i].connection == connection && subscriptions[i].valueHandle == valueHandle) {
				return i;
			}
		}

		return -1;
	}


	// The caller holds the critical section.
	void RemoveSubscription(uint8 index) {
		subscriptionCount--;
		subscriptions[index] = subscriptions[subscriptionCount];
	}


	// Only the display action is handled. Numeric comparison, keyboard entry and out-of-band data are not, so a pairing
	// that needs them is left waiting until the stack times out.
	void HandlePasskey(struct ble_gap_event *event) {
		if (event->passkey.params.action != BLE_SM_IOACT_DISP) {
			return;
		}

		ble_sm_io io = {};
		io.action = BLE_SM_IOACT_DISP;
		io.passkey = esp_random() % 1000000;
		if (ble_sm_inject_io(event->passkey.conn_handle, &io) == 0 && onPasskeyDisplay != nullptr) {
			onPasskeyDisplay(event->passkey.conn_handle, io.passkey);
		}
	}


	// The NimBLE example policy: a peer that pairs again replaces its old bond. That gives up the protection of the
	// old bond so that a peer which lost its keys can reconnect.
	static int HandleRepeatPairing(ConnectionHandle connection) {
		ble_gap_conn_desc desc = {};
		if (ble_gap_conn_find(connection, &desc) == 0) {
			ble_store_util_delete_peer(&desc.peer_id_addr);
		}

		return BLE_GAP_REPEAT_PAIRING_RETRY;
	}


	void ReportScanResult(const ble_gap_disc_desc& report) {
		if (scanCallback == nullptr) {
			return;
		}

		ScanResult result;
		result.address = ToAddress(report.addr);
		result.rssi = report.rssi;
		result.data = report.data;
		result.dataSize = report.length_data;
		result.connectable = (report.event_type == BLE_HCI_ADV_RPT_EVTYPE_ADV_IND) || (report.event_type == BLE_HCI_ADV_RPT_EVTYPE_DIR_IND);
		result.scanResponse = (report.event_type == BLE_HCI_ADV_RPT_EVTYPE_SCAN_RSP);
		scanCallback(result);
	}


	Characteristic *FindCharacteristic(uint16 valueHandle) {
		for (Service *service = services; service != nullptr; service = service->next) {
			for (Characteristic *characteristic = service->characteristics; characteristic != nullptr; characteristic = characteristic->next) {
				if (characteristic->valueHandle == valueHandle) {
					return characteristic;
				}
			}
		}

		return nullptr;
	}


	// Called in the NimBLE host task after the host has synced with the controller.
	static void OnSync() {
		if (instance != nullptr) {
			instance->hostSynced = true;
		}
	}


	static void OnReset(int reason) {
		(void)reason;
		if (instance != nullptr) {
			instance->hostSynced = false;
		}
	}


	// The flag is set before nimble_port_freertos_deinit() deletes this task, so the teardown's wait sees it.
	static void HostTask(void *argument) {
		(void)argument;
		nimble_port_run();
		if (instance != nullptr) {
			instance->hostExited = true;
		}

		nimble_port_freertos_deinit();
	}


	// NimBLE counts intervals and windows in units of 0.625 ms.
	static constexpr uint16 MsToUnits(uint32 ms) {
		return static_cast<uint16>(ms * 8 / 5);
	}


	// 0 means the operation runs until it is stopped.
	static int32 Duration(uint32 ms) {
		if (ms == 0 || ms > static_cast<uint32>(BLE_HS_FOREVER)) {
			return BLE_HS_FOREVER;
		}

		return static_cast<int32>(ms);
	}


	static ResultStatus StoreUuid(const Uuid& uuid, ble_uuid_any_t& out) {
		if (uuid.size == 2) {
			out.u16 = ToNimble16(uuid);
			return ResultStatus::ok;
		}

		if (uuid.size == Uuid::maxSize) {
			out.u128 = ToNimble128(uuid);
			return ResultStatus::ok;
		}

		return ResultStatus::invalidParameter;
	}


	static ble_uuid16_t ToNimble16(const Uuid& uuid) {
		ble_uuid16_t result = {};
		result.u.type = BLE_UUID_TYPE_16;
		result.value = ByteConverter::Get<uint16, ByteOrder::big>(uuid.bytes, 0);
		return result;
	}


	// NimBLE keeps the 128-bit value little-endian, the reverse of the written order.
	static ble_uuid128_t ToNimble128(const Uuid& uuid) {
		ble_uuid128_t result = {};
		result.u.type = BLE_UUID_TYPE_128;
		for (uint8 i = 0; i < Uuid::maxSize; i++) {
			result.value[i] = uuid.bytes[Uuid::maxSize - 1 - i];
		}

		return result;
	}


	// NimBLE stores addresses little-endian. MacAddress is in the order printed.
	static MacAddress ToMacAddress(const uint8 *littleEndian) {
		MacAddress result;
		for (uint8 i = 0; i < MacAddress::size; i++) {
			result.bytes[i] = littleEndian[MacAddress::size - 1 - i];
		}

		return result;
	}


	static Address ToAddress(const ble_addr_t& addr) {
		Address result;
		result.address = ToMacAddress(addr.val);
		bool random = (addr.type == BLE_ADDR_RANDOM) || (addr.type == BLE_ADDR_RANDOM_ID);
		result.type = random ? AddressType::Random : AddressType::Public;
		return result;
	}


	static ble_gatt_chr_flags CastFlags(const Characteristic& characteristic) {
		ble_gatt_chr_flags flags = 0;

		if (characteristic.properties.read) {
			flags |= BLE_GATT_CHR_F_READ;
			flags |= SecurityFlags(characteristic.readSecurity, BLE_GATT_CHR_F_READ_ENC, BLE_GATT_CHR_F_READ_AUTHEN);
		}

		if (characteristic.properties.write) {
			flags |= BLE_GATT_CHR_F_WRITE;
			flags |= SecurityFlags(characteristic.writeSecurity, BLE_GATT_CHR_F_WRITE_ENC, BLE_GATT_CHR_F_WRITE_AUTHEN);
		}

		if (characteristic.properties.writeWithoutResponse) {
			flags |= BLE_GATT_CHR_F_WRITE_NO_RSP;
			flags |= SecurityFlags(characteristic.writeSecurity, BLE_GATT_CHR_F_WRITE_ENC, BLE_GATT_CHR_F_WRITE_AUTHEN);
		}

		if (characteristic.properties.notify) {
			flags |= BLE_GATT_CHR_F_NOTIFY;
		}

		if (characteristic.properties.indicate) {
			flags |= BLE_GATT_CHR_F_INDICATE;
		}

		// A notification carries the value, so subscribing needs what a read needs. NimBLE puts these flags on the write of the Client
		// Characteristic Configuration (ble_gatts.c:275-292). Without them any peer could subscribe over an open link.
		if (characteristic.properties.notify || characteristic.properties.indicate) {
			flags |= SecurityFlags(characteristic.readSecurity, BLE_GATT_CHR_F_NOTIFY_INDICATE_ENC, BLE_GATT_CHR_F_NOTIFY_INDICATE_AUTHEN);
		}

		return flags;
	}


	static ble_gatt_chr_flags SecurityFlags(Security security, ble_gatt_chr_flags encrypted, ble_gatt_chr_flags authenticated) {
		switch (security) {
			case Security::Encrypted:
				return encrypted;

			case Security::Authenticated:
				return authenticated;

			default:
				return 0;
		}
	}


	// The ATT permissions of a descriptor, which NimBLE checks at ble_gatts.c:757-790 (ble_att_svr_register). The bits are the
	// ble_att.h ones at 227-245, and the security levels are the same as those of CastFlags().
	static uint8 CastAttFlags(const Descriptor& descriptor) {
		uint8 flags = 0;

		if (descriptor.permissions.read) {
			flags |= BLE_ATT_F_READ;
			flags |= DescriptorSecurityFlags(descriptor.readSecurity, BLE_ATT_F_READ_ENC, BLE_ATT_F_READ_AUTHEN);
		}

		if (descriptor.permissions.write) {
			flags |= BLE_ATT_F_WRITE;
			flags |= DescriptorSecurityFlags(descriptor.writeSecurity, BLE_ATT_F_WRITE_ENC, BLE_ATT_F_WRITE_AUTHEN);
		}

		return flags;
	}


	static uint8 DescriptorSecurityFlags(Security security, uint8 encrypted, uint8 authenticated) {
		switch (security) {
			case Security::Encrypted:
				return encrypted;

			case Security::Authenticated:
				return authenticated;

			default:
				return 0;
		}
	}


	static uint8 CastIoCapability(IoCapability capability) {
		switch (capability) {
			case IoCapability::DisplayOnly:
				return BLE_SM_IO_CAP_DISP_ONLY;

			case IoCapability::KeyboardOnly:
				return BLE_SM_IO_CAP_KEYBOARD_ONLY;

			case IoCapability::DisplayYesNo:
				return BLE_SM_IO_CAP_DISP_YES_NO;

			case IoCapability::KeyboardDisplay:
				return BLE_SM_IO_CAP_KEYBOARD_DISP;

			case IoCapability::None:
			default:
				return BLE_SM_IO_CAP_NO_IO;
		}
	}


	bool IsRunning() const {
		return peripheryState != PeripheryState::deinitialized && started;
	}


	// NimBLE keeps the peer address little-endian, the reverse of the order it is printed in.
	static ble_addr_t ToNimbleAddress(const Address& address) {
		ble_addr_t result = {};
		result.type = (address.type == AddressType::Random) ? BLE_ADDR_RANDOM : BLE_ADDR_PUBLIC;
		for (uint8 i = 0; i < MacAddress::size; i++) {
			result.val[i] = address.address.bytes[MacAddress::size - 1 - i];
		}

		return result;
	}


	// Takes a free slot for the connection. nullptr when the connection already has an operation, or when every slot is in use.
	ClientOperation *AcquireOperation(ConnectionHandle connection, ClientOperationKind kind) {
		ClientOperation *result = nullptr;
		bool connectionBusy = false;

		System::CriticalSection(true);
		for (ClientOperation& slot : clientOperations) {
			if (slot.kind == ClientOperationKind::None) {
				if (result == nullptr) {
					result = &slot;
				}
			} else if (slot.connection == connection) {
				connectionBusy = true;
			}
		}

		if (connectionBusy) {
			result = nullptr;
		}

		if (result != nullptr) {
			result->kind = kind;
			result->connection = connection;
			result->overflow = false;
			result->count = 0;
		}

		System::CriticalSection(false);
		return result;
	}


	// Frees the slot. The callbacks are cleared first, so a slot is free only when none of its callbacks is left.
	static void ReleaseOperation(ClientOperation& operation) {
		operation.countCallback = nullptr;
		operation.completionCallback = nullptr;
		operation.characteristic = nullptr;

		System::CriticalSection(true);
		operation.kind = ClientOperationKind::None;
		System::CriticalSection(false);
	}


	// Returns the status of the NimBLE call that started the operation. A failed call frees the slot, and its callback never runs.
	static ResultStatus StartOperation(ClientOperation& operation, int rc) {
		if (rc != 0) {
			ReleaseOperation(operation);
			return MapError(rc);
		}

		return ResultStatus::ok;
	}


	// Frees the slot, then runs the callback of the operation. The callbacks are copied first, so one can start the next operation.
	static void CompleteOperation(ClientOperation& operation, ResultStatus status, uint16 count) {
		CountCallback countCallback = operation.countCallback;
		CompletionCallback completionCallback = operation.completionCallback;
		ReleaseOperation(operation);

		if (countCallback != nullptr) {
			countCallback(status, count);
		}

		if (completionCallback != nullptr) {
			completionCallback(status);
		}
	}


	// The status that ends a discovery: ok, bufferOverflow when the span was too small, or the failure that NimBLE reported.
	static ResultStatus EndStatus(const ClientOperation& operation, int status) {
		if (status == 0 || status == BLE_HS_EDONE) {
			return operation.overflow ? ResultStatus::bufferOverflow : ResultStatus::ok;
		}

		return MapCompletion(status);
	}


	// Called in the host task for each service of a service search. The last call has BLE_HS_EDONE and no service.
	static int OnDiscoverService(uint16 connection, const ble_gatt_error *error, const ble_gatt_svc *service, void *argument) {
		(void)connection;
		ClientOperation& operation = *static_cast<ClientOperation *>(argument);
		if (service == nullptr || error->status != 0) {
			CompleteOperation(operation, EndStatus(operation, error->status), operation.count);
			return 0;
		}

		if (operation.count >= operation.services.size()) {
			operation.overflow = true;
			return 0;
		}

		RemoteService& entry = operation.services[operation.count];
		entry.uuid = FromNimble(&service->uuid.u);
		entry.startHandle = service->start_handle;
		entry.endHandle = service->end_handle;
		operation.count++;
		return 0;
	}


	// Called in the host task for each characteristic. A characteristic ends where the next one's declaration begins, so the
	// previous entry takes this declaration's handle minus one. The last entry ends with the service (set in the end call).
	static int OnDiscoverCharacteristic(uint16 connection, const ble_gatt_error *error, const ble_gatt_chr *characteristic, void *argument) {
		(void)connection;
		ClientOperation& operation = *static_cast<ClientOperation *>(argument);
		if (characteristic == nullptr || error->status != 0) {
			bool ended = (error->status == 0 || error->status == BLE_HS_EDONE);
			if (ended && !operation.overflow && operation.count > 0) {
				operation.characteristics[static_cast<uint16>(operation.count - 1)].endHandle = operation.serviceEndHandle;
			}

			CompleteOperation(operation, EndStatus(operation, error->status), operation.count);
			return 0;
		}

		// Once the span is full the entries stop, so the last stored entry keeps the end of the first characteristic that did not fit.
		if (operation.overflow) {
			return 0;
		}

		if (operation.count > 0) {
			operation.characteristics[static_cast<uint16>(operation.count - 1)].endHandle = static_cast<uint16>(characteristic->def_handle - 1);
		}

		if (operation.count >= operation.characteristics.size()) {
			operation.overflow = true;
			return 0;
		}

		RemoteCharacteristic& entry = operation.characteristics[operation.count];
		entry.uuid = FromNimble(&characteristic->uuid.u);
		entry.properties = CastProperties(characteristic->properties);
		entry.declarationHandle = characteristic->def_handle;
		entry.valueHandle = characteristic->val_handle;
		entry.endHandle = operation.serviceEndHandle;
		entry.clientConfigurationHandle = 0;
		operation.count++;
		return 0;
	}


	// Called in the host task for each descriptor of a characteristic. The Client Characteristic Configuration is recorded on the
	// characteristic even when the span has no room for its entry, so a subscription still finds it.
	static int OnDiscoverDescriptor(uint16 connection, const ble_gatt_error *error, uint16 valueHandle, const ble_gatt_dsc *descriptor, void *argument) {
		(void)connection;
		(void)valueHandle;
		ClientOperation& operation = *static_cast<ClientOperation *>(argument);
		if (descriptor == nullptr || error->status != 0) {
			CompleteOperation(operation, EndStatus(operation, error->status), operation.count);
			return 0;
		}

		Uuid uuid = FromNimble(&descriptor->uuid.u);
		if (uuid == Uuid(clientCharacteristicConfigurationUuid) && operation.characteristic != nullptr) {
			operation.characteristic->clientConfigurationHandle = descriptor->handle;
		}

		if (operation.count >= operation.descriptors.size()) {
			operation.overflow = true;
			return 0;
		}

		RemoteDescriptor& entry = operation.descriptors[operation.count];
		entry.uuid = uuid;
		entry.handle = descriptor->handle;
		operation.count++;
		return 0;
	}


	// Called in the host task for each part of a value, and once more at its end with BLE_HS_EDONE and no attribute (ble_gattc.c:3969-4016).
	// A return value other than 0 ends the procedure with no further call.
	static int OnReadPart(uint16 connection, const ble_gatt_error *error, ble_gatt_attr *attribute, void *argument) {
		(void)connection;
		ClientOperation& operation = *static_cast<ClientOperation *>(argument);
		if (error->status == 0 && attribute != nullptr && attribute->om != nullptr) {
			uint16 length = static_cast<uint16>(OS_MBUF_PKTLEN(attribute->om));
			uint16 room = static_cast<uint16>(operation.readBuffer.size() - operation.count);
			uint16 taken = (length < room) ? length : room;
			if (taken > 0) {
				uint16 copied = 0;

				// ble_hs_mbuf_to_flat(): ble_hs_mbuf.h:71. NimBLE frees the mbuf after the callback, so it is not freed here.
				ble_hs_mbuf_to_flat(attribute->om, operation.readBuffer.data() + operation.count, taken, &copied);
				operation.count = static_cast<uint16>(operation.count + taken);
			}

			if (length > room) {
				CompleteOperation(operation, ResultStatus::bufferOverflow, operation.count);
				return BLE_HS_EDONE;
			}

			return 0;
		}

		// A value that fills its last response exactly makes NimBLE ask for one more part (ble_gattc.c:4002-4010). A peer that answers with
		// "attribute not long" or "invalid offset" in place of an empty part has sent the whole value.
		bool pastTheEnd = operation.count > 0
			&& (error->status == BLE_HS_ATT_ERR(BLE_ATT_ERR_ATTR_NOT_LONG) || error->status == BLE_HS_ATT_ERR(BLE_ATT_ERR_INVALID_OFFSET));
		bool complete = error->status == 0 || error->status == BLE_HS_EDONE || pastTheEnd;
		CompleteOperation(operation, complete ? ResultStatus::ok : MapCompletion(error->status), operation.count);
		return 0;
	}


	// Called in the host task for a write and a configuration write. A subscription that failed, and every unsubscription, drops its
	// registration.
	static int OnAttribute(uint16 connection, const ble_gatt_error *error, ble_gatt_attr *attribute, void *argument) {
		(void)connection;
		(void)attribute;
		ClientOperation& operation = *static_cast<ClientOperation *>(argument);
		ResultStatus status = MapCompletion(error->status);

		if (instance != nullptr && operation.characteristic != nullptr) {
			bool dropRegistration = (operation.kind == ClientOperationKind::Unsubscribe)
				|| (operation.kind == ClientOperationKind::Subscribe && status != ResultStatus::ok);
			if (dropRegistration) {
				instance->RemoveRemoteSubscription(operation.connection, operation.characteristic->valueHandle);
			}
		}

		CompleteOperation(operation, status, 0);
		return 0;
	}


	// Writes the Client Characteristic Configuration for a subscribe or an unsubscribe. A subscription is registered before the write,
	// so a notification that arrives before the completion is delivered, and it is dropped again if the write fails.
	ResultStatus WriteConfiguration(ConnectionHandle connection, RemoteCharacteristic& characteristic, uint8 configuration, CompletionCallback onComplete, ClientOperationKind kind) {
		if (!IsRunning()) {
			return ResultStatus::noInit;
		}

		if (onComplete == nullptr) {
			return ResultStatus::invalidParameter;
		}

		if (characteristic.clientConfigurationHandle == 0) {
			return ResultStatus::notExist;
		}

		bool subscribing = (kind == ClientOperationKind::Subscribe);
		if (subscribing) {
			bool supported = (configuration == cccdIndicate) ? characteristic.properties.indicate : characteristic.properties.notify;
			if (!supported) {
				return ResultStatus::notSupported;
			}

			if (!AddRemoteSubscription(connection, characteristic)) {
				return ResultStatus::busy;
			}
		}

		ClientOperation *operation = AcquireOperation(connection, kind);
		if (operation == nullptr) {
			if (subscribing) {
				RemoveRemoteSubscription(connection, characteristic.valueHandle);
			}

			return ResultStatus::busy;
		}

		operation->characteristic = &characteristic;
		operation->completionCallback = onComplete;
		uint8 value[2] = { configuration, cccdNone };

		// ble_gattc_write_flat(): ble_gatt.h:836-839, with the configuration handle the discovery found.
		int rc = ble_gattc_write_flat(connection, characteristic.clientConfigurationHandle, value, static_cast<uint16>(sizeof(value)), OnAttribute, operation);
		if (rc != 0 && subscribing) {
			RemoveRemoteSubscription(connection, characteristic.valueHandle);
		}

		return StartOperation(*operation, rc);
	}


	// Called in the host task for each notification and indication. The value is copied out of the mbuf for the callback, which
	// runs only for a characteristic that is subscribed on the connection. NimBLE frees the mbuf after the callback, as the
	// notify_rx field says (ble_gap.h:926-928), so it is not freed here.
	void HandleNotification(ConnectionHandle connection, uint16 valueHandle, struct os_mbuf *om, bool indication) {
		RemoteCharacteristic *target = FindRemoteCharacteristic(connection, valueHandle);
		if (target == nullptr || target->onNotify == nullptr) {
			return;
		}

		uint16 length = 0;
		if (om != nullptr) {
			length = static_cast<uint16>(OS_MBUF_PKTLEN(om));
		}

		if (length > maxValueSize) {
			length = maxValueSize;
		}

		uint16 copied = 0;
		if (length > 0) {
			// ble_hs_mbuf_to_flat(): ble_hs_mbuf.h:71
			ble_hs_mbuf_to_flat(om, notificationBytes, length, &copied);
		}

		target->onNotify(connection, std::span<const uint8>(notificationBytes, copied), indication);
	}


	// The caller holds the critical section.
	RemoteSubscription *FindRemoteSubscription(ConnectionHandle connection, uint16 valueHandle) {
		for (RemoteSubscription& remote : remoteSubscriptions) {
			if (remote.inUse && remote.connection == connection && remote.valueHandle == valueHandle) {
				return &remote;
			}
		}

		return nullptr;
	}


	RemoteCharacteristic *FindRemoteCharacteristic(ConnectionHandle connection, uint16 valueHandle) {
		RemoteCharacteristic *result = nullptr;

		System::CriticalSection(true);
		RemoteSubscription *remote = FindRemoteSubscription(connection, valueHandle);
		if (remote != nullptr) {
			result = remote->characteristic;
		}

		System::CriticalSection(false);
		return result;
	}


	// False when the characteristic is already subscribed on the connection, or the table is full.
	bool AddRemoteSubscription(ConnectionHandle connection, RemoteCharacteristic& characteristic) {
		bool added = false;

		System::CriticalSection(true);
		if (FindRemoteSubscription(connection, characteristic.valueHandle) == nullptr) {
			for (RemoteSubscription& remote : remoteSubscriptions) {
				if (!remote.inUse) {
					remote.connection = connection;
					remote.valueHandle = characteristic.valueHandle;
					remote.characteristic = &characteristic;
					remote.inUse = true;
					added = true;
					break;
				}
			}
		}

		System::CriticalSection(false);
		return added;
	}


	void RemoveRemoteSubscription(ConnectionHandle connection, uint16 valueHandle) {
		System::CriticalSection(true);
		RemoteSubscription *remote = FindRemoteSubscription(connection, valueHandle);
		if (remote != nullptr) {
			*remote = RemoteSubscription();
		}

		System::CriticalSection(false);
	}


	// The Uuid of a NimBLE UUID. NimBLE keeps 128-bit values little-endian, and a 16-bit value in host order.
	static Uuid FromNimble(const ble_uuid_t *uuid) {
		Uuid result;
		if (uuid->type == BLE_UUID_TYPE_16) {
			result = Uuid(reinterpret_cast<const ble_uuid16_t *>(uuid)->value);
		} else if (uuid->type == BLE_UUID_TYPE_128) {
			const ble_uuid128_t *full = reinterpret_cast<const ble_uuid128_t *>(uuid);
			for (uint8 i = 0; i < Uuid::maxSize; i++) {
				result.bytes[i] = full->value[Uuid::maxSize - 1 - i];
			}

			result.size = Uuid::maxSize;
		}

		return result;
	}


	// The property bits of a characteristic (ble_gatt.h:84-96).
	static Properties CastProperties(uint8 flags) {
		Properties result;
		result.read = (flags & BLE_GATT_CHR_PROP_READ) != 0;
		result.write = (flags & BLE_GATT_CHR_PROP_WRITE) != 0;
		result.writeWithoutResponse = (flags & BLE_GATT_CHR_PROP_WRITE_NO_RSP) != 0;
		result.notify = (flags & BLE_GATT_CHR_PROP_NOTIFY) != 0;
		result.indicate = (flags & BLE_GATT_CHR_PROP_INDICATE) != 0;
		return result;
	}


	// The status of a GATT procedure's NimBLE status. 0 and BLE_HS_EDONE are ok. An ATT error is BLE_HS_ATT_ERR(code) (ble_hs.h:168).
	static ResultStatus MapCompletion(int status) {
		switch (status) {
			case 0:
			case BLE_HS_EDONE:
				return ResultStatus::ok;

			case BLE_HS_ETIMEOUT:
				return ResultStatus::timeout;

			case BLE_HS_ENOTCONN:
				return ResultStatus::noConnection;

			case BLE_HS_ENOMEM:
				return ResultStatus::outOfMemory;

			case BLE_HS_EINVAL:
			case BLE_HS_EMSGSIZE:
				return ResultStatus::invalidParameter;

			default:
				break;
		}

		if (status > BLE_HS_ERR_ATT_BASE && status <= BLE_HS_ERR_ATT_BASE + 0xFF) {
			switch (status - BLE_HS_ERR_ATT_BASE) {
				case BLE_ATT_ERR_ATTR_NOT_FOUND:
					return ResultStatus::notExist;

				case BLE_ATT_ERR_READ_NOT_PERMITTED:
				case BLE_ATT_ERR_WRITE_NOT_PERMITTED:
					return ResultStatus::accessError;

				case BLE_ATT_ERR_INSUFFICIENT_AUTHEN:
				case BLE_ATT_ERR_INSUFFICIENT_AUTHOR:
				case BLE_ATT_ERR_INSUFFICIENT_ENC:
					return ResultStatus::authenticationFailed;

				default:
					break;
			}
		}

		return ResultStatus::error;
	}


	static ResultStatus MapError(int rc) {
		switch (rc) {
			case 0:
				return ResultStatus::ok;

			case BLE_HS_EALREADY:
			case BLE_HS_EBUSY:
				return ResultStatus::busy;

			case BLE_HS_ENOTCONN:
				return ResultStatus::noConnection;

			case BLE_HS_EINVAL:
			case BLE_HS_EMSGSIZE:
				return ResultStatus::invalidParameter;

			case BLE_HS_ENOMEM:
				return ResultStatus::outOfMemory;

			default:
				return ResultStatus::error;
		}
	}
};
