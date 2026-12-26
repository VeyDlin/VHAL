#pragma once
#include <Adapter/BleAdapter.h>
#include "Ble/BleConversions.h"
#include "Ble/BleGattClient.h"
#include <zephyr/kernel.h>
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


	ConnectionSlot connections[maxConnections] = {};
	bt_conn_cb connectionCallbacks = {};
	bt_gatt_cb gattCallbacks = {};
	bool callbacksRegistered = false;

#if defined(CONFIG_BT_CENTRAL)
	// The attempt of the central role. centralAttempt holds the reference that bt_conn_le_create() gave, from the start of the attempt
	// until its end. It is null while the attempt has not returned to Connect(), and centralEnded records an attempt that ended in that
	// time. centralBusy is set from Connect() until the attempt ends.
	bt_conn *centralAttempt = nullptr;
	bool centralBusy = false;
	bool centralEnded = false;
	bool centralCancelRequested = false;
#endif

	// Serialises the events that the system work queue raises, and Stop(), so that no event runs after Stop() returns.
	k_mutex eventGate = {};

	static inline BleAdapterZephyr *instance = nullptr;


public:
	BleAdapterZephyr() {
		k_mutex_init(&eventGate);
	}


	BleAdapterZephyr(const BleAdapterZephyr&) = delete;
	BleAdapterZephyr& operator=(const BleAdapterZephyr&) = delete;


#if defined(CONFIG_BT_CENTRAL)
	// The central role. The attempt uses the connection object that bt_conn_le_create() creates. The host returns before the attempt
	// ends, so the event may come first (see EndCentralAttempt()). The timeout is rounded up to the 10 ms units of the host.
	ResultStatus Connect(const Address& peer, const ConnectConfig& config) override {
		if (!started) {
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
		if (!started) {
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
		if (!started) {
			return ResultStatus::noInit;
		}

		bt_conn *conn = AcquireConnection(connection);
		ResultStatus status = BleGattClient::DiscoverServices(conn, connection, services, onComplete);
		ReleaseConnection(conn);
		return status;
	}


	ResultStatus DiscoverService(ConnectionHandle connection, const Uuid& uuid, std::span<RemoteService> services, CountCallback onComplete) override {
		if (!started) {
			return ResultStatus::noInit;
		}

		bt_conn *conn = AcquireConnection(connection);
		ResultStatus status = BleGattClient::DiscoverService(conn, connection, uuid, services, onComplete);
		ReleaseConnection(conn);
		return status;
	}


	ResultStatus DiscoverCharacteristics(ConnectionHandle connection, const RemoteService& service, std::span<RemoteCharacteristic> characteristics, CountCallback onComplete) override {
		if (!started) {
			return ResultStatus::noInit;
		}

		bt_conn *conn = AcquireConnection(connection);
		ResultStatus status = BleGattClient::DiscoverCharacteristics(conn, connection, service, characteristics, onComplete);
		ReleaseConnection(conn);
		return status;
	}


	ResultStatus DiscoverDescriptors(ConnectionHandle connection, RemoteCharacteristic& characteristic, std::span<RemoteDescriptor> descriptors, CountCallback onComplete) override {
		if (!started) {
			return ResultStatus::noInit;
		}

		bt_conn *conn = AcquireConnection(connection);
		ResultStatus status = BleGattClient::DiscoverDescriptors(conn, connection, characteristic, descriptors, onComplete);
		ReleaseConnection(conn);
		return status;
	}


	ResultStatus ReadCharacteristic(ConnectionHandle connection, const RemoteCharacteristic& characteristic, std::span<uint8> buffer, CountCallback onComplete) override {
		if (!started) {
			return ResultStatus::noInit;
		}

		bt_conn *conn = AcquireConnection(connection);
		ResultStatus status = BleGattClient::ReadCharacteristic(conn, connection, characteristic, buffer, onComplete);
		ReleaseConnection(conn);
		return status;
	}


	ResultStatus WriteCharacteristic(ConnectionHandle connection, const RemoteCharacteristic& characteristic, std::span<const uint8> value, CompletionCallback onComplete) override {
		if (!started) {
			return ResultStatus::noInit;
		}

		bt_conn *conn = AcquireConnection(connection);
		ResultStatus status = BleGattClient::WriteCharacteristic(conn, connection, characteristic, value, onComplete);
		ReleaseConnection(conn);
		return status;
	}


	ResultStatus WriteCharacteristicWithoutResponse(ConnectionHandle connection, const RemoteCharacteristic& characteristic, std::span<const uint8> value) override {
		if (!started) {
			return ResultStatus::noInit;
		}

		bt_conn *conn = AcquireConnection(connection);
		ResultStatus status = BleGattClient::WriteCharacteristicWithoutResponse(conn, connection, characteristic, value);
		ReleaseConnection(conn);
		return status;
	}


	ResultStatus Subscribe(ConnectionHandle connection, RemoteCharacteristic& characteristic, bool indicate, CompletionCallback onComplete) override {
		if (!started) {
			return ResultStatus::noInit;
		}

		bt_conn *conn = AcquireConnection(connection);
		ResultStatus status = BleGattClient::Subscribe(conn, connection, characteristic, indicate, onComplete);
		ReleaseConnection(conn);
		return status;
	}


	ResultStatus Unsubscribe(ConnectionHandle connection, RemoteCharacteristic& characteristic, CompletionCallback onComplete) override {
		if (!started) {
			return ResultStatus::noInit;
		}

		bt_conn *conn = AcquireConnection(connection);
		ResultStatus status = BleGattClient::Unsubscribe(conn, connection, characteristic, onComplete);
		ReleaseConnection(conn);
		return status;
	}
#endif


protected:
	ResultStatus Initialization() override {
		ResultStatus status = BeforeInitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		if (started) {
			return ResultStatus::busy;
		}

		instance = this;
		RegisterCallbacks();

		// bt_enable(nullptr) waits until the host and the controller are ready, so it runs in a thread (decision 13).
		int rc = bt_enable(nullptr);
		if (rc != 0) {
			instance = nullptr;
			return BleConversions::MapError(rc);
		}

#if defined(CONFIG_BT_SETTINGS)
		rc = settings_load();
		if (rc != 0) {
			bt_disable();
			instance = nullptr;
			return BleConversions::MapError(rc);
		}
#endif

		if (parameters.deviceName != nullptr) {
			rc = bt_set_name(parameters.deviceName);
			if (rc != 0) {
				bt_disable();
				instance = nullptr;
				return BleConversions::MapError(rc);
			}
		}

		rc = bt_set_appearance(parameters.appearance);
		if (rc != 0) {
			bt_disable();
			instance = nullptr;
			return BleConversions::MapError(rc);
		}

		started = true;
		return AfterInitialization();
	}


private:
	void RegisterCallbacks() {
		if (callbacksRegistered) {
			return;
		}

		callbacksRegistered = true;
		connectionCallbacks.connected = OnConnected;
		connectionCallbacks.disconnected = OnDisconnected;
		connectionCallbacks.recycled = OnRecycled;
		gattCallbacks.att_mtu_updated = OnMtuUpdated;
		bt_conn_cb_register(&connectionCallbacks);
		bt_gatt_cb_register(&gattCallbacks);
	}


	// Runs in the Bluetooth receive work queue. A failed attempt has err set: it is the central role's, and it is not a connection here.
	static void OnConnected(bt_conn *conn, uint8 err) {
		if (instance == nullptr) {
			return;
		}

#if defined(CONFIG_BT_CENTRAL)
		instance->EndCentralAttempt(conn, err);
#endif

		if (err != 0) {
			return;
		}

		instance->HandleConnected(conn);
	}


	// Runs in the Bluetooth receive work queue, or in the thread that calls bt_disable() (Stop), while the disconnect runs. The reference
	// is given back here, so the host can free the connection object once its own last reference is gone. The Disconnected event waits
	// for recycled, because the object is still held in this callback (zephyr-ble.md, decision 3).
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
		System::CriticalSection(false);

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

#if defined(CONFIG_BT_GATT_CLIENT)
		BleGattClient::ConnectionEnded(index);
#endif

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
			RaiseEvent(cancelled ? Event::ConnectCancelled : Event::ConnectFailed, invalidConnection);
		}
	}


	// A success is a central attempt when the connection has the central role: the peripheral role is set on a connection the
	// peripheral accepted (hci_core.c, the role of the connection complete event). An error is the attempt's unless it is the
	// advertising timeout of the peripheral role (hci_core.c, enh_conn_complete_error_handle).
	static bool IsCentralAttempt(bt_conn *conn, uint8 err) {
		if (err != 0) {
			return err != BT_HCI_ERR_ADV_TIMEOUT;
		}

		bt_conn_info info = {};
		if (bt_conn_get_info(conn, &info) != 0) {
			return false;
		}

		return info.role == BT_CONN_ROLE_CENTRAL;
	}
#endif


#if defined(CONFIG_BT_GATT_CLIENT)
	// Returns a reference to the connection object of the handle, which the caller gives back with ReleaseConnection(). Null when the
	// handle has no connection.
	bt_conn *AcquireConnection(ConnectionHandle connection) {
		bt_conn *result = nullptr;
		if (connection < maxConnections) {
			System::CriticalSection(true);
			if (connections[connection].conn != nullptr) {
				result = bt_conn_ref(connections[connection].conn);
			}

			System::CriticalSection(false);
		}

		return result;
	}


	static void ReleaseConnection(bt_conn *conn) {
		if (conn != nullptr) {
			bt_conn_unref(conn);
		}
	}
#endif
};
