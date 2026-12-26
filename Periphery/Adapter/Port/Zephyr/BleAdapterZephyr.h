#pragma once
#include <Adapter/BleAdapter.h>
#include "Ble/BleConversions.h"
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

	// Serialises the events that the system work queue raises, and Stop(), so that no event runs after Stop() returns.
	k_mutex eventGate = {};

	static inline BleAdapterZephyr *instance = nullptr;


public:
	BleAdapterZephyr() {
		k_mutex_init(&eventGate);
	}


	BleAdapterZephyr(const BleAdapterZephyr&) = delete;
	BleAdapterZephyr& operator=(const BleAdapterZephyr&) = delete;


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
		if (err != 0 || instance == nullptr) {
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
};
