#pragma once
#include <Adapter/BleAdapter.h>
#include "Ble/BleConversions.h"
#include "Ble/BleGattTable.h"
#include <cstdint>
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

	// The longest value a notification or an indication carries: the ATT attribute length limit (att.h).
	static constexpr uint16 maxValueSize = BT_ATT_MAX_ATTRIBUTE_LEN;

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

	BleGattTable<maxServices, maxCharacteristics, maxDescriptors> gattTable;

	// One indication in flight per connection. The host keeps the parameters until the confirmation, so each slot has its own.
	bt_gatt_indicate_params indications[maxConnections] = {};

	// Serialises the events that the system work queue raises, and Stop(), so that no event runs after Stop() returns.
	k_mutex eventGate = {};

	static inline BleAdapterZephyr *instance = nullptr;


public:
	BleAdapterZephyr() {
		k_mutex_init(&eventGate);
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

			ResultStatus status = SendToPeer(index, conn, generation, attribute, snapshot, length);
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
		status = gattTable.Build(services);
		if (status != ResultStatus::ok) {
			return status;
		}

		instance = this;
		RegisterCallbacks();

		status = gattTable.Register();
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
		gattTable.Unregister();
		instance = nullptr;
	}


	// Sends the value to one peer. Returns ok for a peer that is not subscribed.
	ResultStatus SendToPeer(uint8 index, bt_conn *conn, uint16 generation, const bt_gatt_attr *attribute, const uint8 *data, uint16 length) {
		bool notify = bt_gatt_is_subscribed(conn, attribute, BT_GATT_CCC_NOTIFY);
		bool indicate = !notify && bt_gatt_is_subscribed(conn, attribute, BT_GATT_CCC_INDICATE);
		if (!notify && !indicate) {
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
		bool busyNow = false;

		System::CriticalSection(true);
		if (connections[index].indicationInFlight) {
			busyNow = true;
		} else {
			connections[index].indicationInFlight = true;
		}

		System::CriticalSection(false);

		if (busyNow) {
			return ResultStatus::busy;
		}

		bt_gatt_indicate_params& params = indications[index];
		params = {};
		params.attr = attribute;
		params.data = data;
		params.len = length;
		params.func = OnIndicated;

		int rc = bt_gatt_indicate(conn, &params);
		if (rc != 0) {
			System::CriticalSection(true);
			if (connections[index].generation == generation) {
				connections[index].indicationInFlight = false;
			}

			System::CriticalSection(false);
		}

		return BleConversions::MapError(rc);
	}


	// Counts one more notification for the slot when the host's pool keeps a buffer for its own answers. The pool is shared by all
	// connections (att_pool, att.c, CONFIG_BT_ATT_TX_COUNT buffers), so the count sums every slot.
	bool ReserveNotification(uint8 index, uint16 generation) {
		bool reserved = false;

		System::CriticalSection(true);
		uint16 total = 0;
		for (uint8 slot = 0; slot < maxConnections; slot++) {
			total = static_cast<uint16>(total + connections[slot].pendingNotifications);
		}

		if (static_cast<uint16>(total + 1U) < CONFIG_BT_ATT_TX_COUNT && connections[index].generation == generation) {
			connections[index].pendingNotifications++;
			reserved = true;
		}

		System::CriticalSection(false);
		return reserved;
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

		System::CriticalSection(true);
		instance->connections[index].indicationInFlight = false;
		System::CriticalSection(false);
	}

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
