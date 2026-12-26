#pragma once
#if defined(CONFIG_BT_GATT_CLIENT)
#include <Adapter/BleAdapter.h>
#include "BleConversions.h"
#include "BleTransmitBudget.h"
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/gatt.h>
#include <cstdint>
#include <cstring>


// The GATT client of BleAdapterZephyr. It runs the discovery, read, write and subscription operations of one connection at a time, and
// keeps the subscriptions of the remote characteristics. The host's client calls carry no user argument and the parameter structures
// are the host's, so the state is static: the host runs one radio, and the adapter holds one instance of the Bluetooth stack.
//
// The caller passes the connection object it holds. A null connection means that the handle has no connection; the operation then
// returns noConnection after its argument checks. The connection handle is the connection's index (bt_conn_index()), which selects the
// operation slot.
//
// Every operation that the host accepts completes through its callback, in the Bluetooth work queue, and the callback runs before the
// adapter's Disconnected event. A request in flight when its connection ends is answered by the host with an error (att.c, att_reset),
// and the status is taken from the connection state: a completion of a connection that is no longer connected is noConnection.
//
// The host's unsubscription does not always answer: when the peer refuses the write and no other subscription of the peer is left, the
// host frees the record of the peer before the answer and calls nothing (gatt.c, gatt_write_ccc_rsp, the lookup before the subscribe
// callback). So Unsubscribe() removes the host's entry, and then completes through a write of the configuration that the stack always
// answers (att.c, the request list of the connection, cleared by att_reset).
class BleGattClient {
public:
	using ConnectionHandle = BleAdapter::ConnectionHandle;
	using RemoteService = BleAdapter::RemoteService;
	using RemoteCharacteristic = BleAdapter::RemoteCharacteristic;
	using RemoteDescriptor = BleAdapter::RemoteDescriptor;
	using CompletionCallback = BleAdapter::CompletionCallback;
	using CountCallback = BleAdapter::CountCallback;

	// One operation slot per connection. The host has a slot for each connection object.
	static constexpr uint8 maxOperations = CONFIG_BT_MAX_CONN;
	static constexpr uint8 maxRemoteSubscriptions = CONFIG_VHAL_BLE_REMOTE_SUBSCRIPTIONS;

	// The longest attribute value of the ATT protocol. A longer value is refused before it is sent.
	static constexpr uint16 maxValueSize = BT_ATT_MAX_ATTRIBUTE_LEN;

	// The ATT header of a write command: the opcode and the handle.
	static constexpr uint16 attWriteHeaderSize = 3;


private:
	enum class OperationKind : uint8 { None, DiscoverServices, DiscoverCharacteristics, DiscoverDescriptors, Read, Write, Subscribe, Unsubscribe };


	// One operation of a connection. The host keeps pointers to the parameter structures, to the UUID and to the value that a
	// write sends, until the callback has run, so the operation holds them. The slot is free before its callback runs, so a
	// callback may start the next operation on the connection.
	struct Operation {
		OperationKind kind = OperationKind::None;
		bool overflow = false;

		// Set while the call that begins the operation runs, until the host has taken or refused the request. A connection that ends in
		// that time leaves the operation to the call: the host refuses the request, and the call returns the status. So the application
		// gets either a status or a completion, never both.
		bool starting = false;

		// Set when the host has reported the end of a subscription request, and the completion waits for the host to remove the
		// subscription (notify with null data). pendingStatus is the status of that completion.
		bool completionWaiting = false;
		ResultStatus pendingStatus = ResultStatus::ok;
		uint16 count = 0;
		uint16 serviceEndHandle = 0;
		std::span<RemoteService> services;
		std::span<RemoteCharacteristic> characteristics;
		std::span<RemoteDescriptor> descriptors;
		std::span<uint8> readBuffer;

		// The characteristic of a descriptor discovery, a read, a write, a subscription or an unsubscription.
		RemoteCharacteristic *characteristic = nullptr;

		// The UUID of a service search. The host reads it while the search runs.
		BleConversions::UuidStorage uuid = {};

		// The value of a configuration write that clears a subscription. The host reads it while the write runs.
		uint8 configurationValue[2] = {};

		bt_gatt_discover_params discoverParams = {};
		bt_gatt_read_params readParams = {};
		bt_gatt_write_params writeParams = {};
		CountCallback countCallback;
		CompletionCallback completionCallback;
	};


	// The subscription of one remote characteristic on one connection. The host keeps the parameters in its list until the subscription
	// is removed, and it calls notify with null data then. ending is set when the subscription is being removed: no notification is
	// delivered from then on. retired is set when the host has removed the parameters from its list while the clear request still
	// refers to them: such an entry is freed by the host's answer to that request, or when the connection ends. starting is set while
	// Subscribe() runs, as in Operation: the call frees the entry when the host refuses the request.
	struct RemoteSubscription {
		bt_gatt_subscribe_params params = {};
		RemoteCharacteristic *characteristic = nullptr;
		ConnectionHandle connection = 0;
		bool inUse = false;
		bool starting = false;
		bool ending = false;
		bool retired = false;
	};


	// The arrays are defined after the class: a nested structure's default member initializers are not usable inside the class.
	static Operation operations[maxOperations];
	static RemoteSubscription subscriptions[maxRemoteSubscriptions];


public:
	// Discovers all services of the connection into the span. The completion gets the count of services stored.
	static ResultStatus DiscoverServices(bt_conn *conn, ConnectionHandle connection, std::span<RemoteService> services, CountCallback onComplete) {
		if (onComplete == nullptr) {
			return ResultStatus::invalidParameter;
		}

		if (conn == nullptr) {
			return ResultStatus::noConnection;
		}

		if (!AcquireOperation(connection, OperationKind::DiscoverServices)) {
			return ResultStatus::busy;
		}

		Operation& operation = operations[connection];
		operation.services = services;
		operation.countCallback = onComplete;
		operation.discoverParams.uuid = nullptr;
		operation.discoverParams.func = OnDiscoverService;
		operation.discoverParams.type = static_cast<uint8>(BT_GATT_DISCOVER_PRIMARY);
		operation.discoverParams.start_handle = BT_ATT_FIRST_ATTRIBUTE_HANDLE;
		operation.discoverParams.end_handle = BT_ATT_LAST_ATTRIBUTE_HANDLE;
		return StartOperation(connection, [&]() -> int {
			return bt_gatt_discover(conn, &operation.discoverParams);
		});
	}


	// Discovers the services with the UUID. Otherwise as DiscoverServices().
	static ResultStatus DiscoverService(bt_conn *conn, ConnectionHandle connection, const BleAdapter::Uuid& uuid, std::span<RemoteService> services, CountCallback onComplete) {
		if (onComplete == nullptr || !uuid.IsValid()) {
			return ResultStatus::invalidParameter;
		}

		if (conn == nullptr) {
			return ResultStatus::noConnection;
		}

		if (!AcquireOperation(connection, OperationKind::DiscoverServices)) {
			return ResultStatus::busy;
		}

		Operation& operation = operations[connection];
		ResultStatus status = BleConversions::StoreUuid(uuid, operation.uuid);
		if (status != ResultStatus::ok) {
			ReleaseOperation(connection);
			return status;
		}

		operation.services = services;
		operation.countCallback = onComplete;
		operation.discoverParams.uuid = BleConversions::UuidOf(operation.uuid);
		operation.discoverParams.func = OnDiscoverService;
		operation.discoverParams.type = static_cast<uint8>(BT_GATT_DISCOVER_PRIMARY);
		operation.discoverParams.start_handle = BT_ATT_FIRST_ATTRIBUTE_HANDLE;
		operation.discoverParams.end_handle = BT_ATT_LAST_ATTRIBUTE_HANDLE;
		return StartOperation(connection, [&]() -> int {
			return bt_gatt_discover(conn, &operation.discoverParams);
		});
	}


	// Discovers the characteristics of the service. Each endHandle is the handle before the next characteristic, and the last one ends
	// with the service. The span holds what fits: when the peer has more, the completion gets bufferOverflow and the count is the span.
	static ResultStatus DiscoverCharacteristics(bt_conn *conn, ConnectionHandle connection, const RemoteService& service, std::span<RemoteCharacteristic> characteristics, CountCallback onComplete) {
		if (onComplete == nullptr || service.startHandle == 0 || service.endHandle < service.startHandle) {
			return ResultStatus::invalidParameter;
		}

		if (conn == nullptr) {
			return ResultStatus::noConnection;
		}

		if (!AcquireOperation(connection, OperationKind::DiscoverCharacteristics)) {
			return ResultStatus::busy;
		}

		Operation& operation = operations[connection];
		operation.characteristics = characteristics;
		operation.serviceEndHandle = service.endHandle;
		operation.countCallback = onComplete;
		operation.discoverParams.uuid = nullptr;
		operation.discoverParams.func = OnDiscoverCharacteristic;
		operation.discoverParams.type = static_cast<uint8>(BT_GATT_DISCOVER_CHARACTERISTIC);
		operation.discoverParams.start_handle = service.startHandle;
		operation.discoverParams.end_handle = service.endHandle;
		return StartOperation(connection, [&]() -> int {
			return bt_gatt_discover(conn, &operation.discoverParams);
		});
	}


	// Discovers the descriptors after the value handle, up to the end handle of the characteristic, and sets clientConfigurationHandle
	// when the Client Characteristic Configuration is among them. A value that is the last handle of its range has no descriptors:
	// notExist at once, with no callback.
	static ResultStatus DiscoverDescriptors(bt_conn *conn, ConnectionHandle connection, RemoteCharacteristic& characteristic, std::span<RemoteDescriptor> descriptors, CountCallback onComplete) {
		if (onComplete == nullptr || characteristic.valueHandle == 0 || characteristic.endHandle == 0) {
			return ResultStatus::invalidParameter;
		}

		if (characteristic.valueHandle >= characteristic.endHandle) {
			return ResultStatus::notExist;
		}

		if (conn == nullptr) {
			return ResultStatus::noConnection;
		}

		if (!AcquireOperation(connection, OperationKind::DiscoverDescriptors)) {
			return ResultStatus::busy;
		}

		Operation& operation = operations[connection];
		characteristic.clientConfigurationHandle = 0;
		operation.descriptors = descriptors;
		operation.characteristic = &characteristic;
		operation.countCallback = onComplete;
		operation.discoverParams.uuid = nullptr;
		operation.discoverParams.func = OnDiscoverDescriptor;
		operation.discoverParams.type = static_cast<uint8>(BT_GATT_DISCOVER_DESCRIPTOR);
		operation.discoverParams.start_handle = static_cast<uint16>(characteristic.valueHandle + 1U);
		operation.discoverParams.end_handle = characteristic.endHandle;
		return StartOperation(connection, [&]() -> int {
			return bt_gatt_discover(conn, &operation.discoverParams);
		});
	}


	// Reads the value into the buffer from offset 0. A value longer than one PDU is read whole: the host continues the read while the
	// callback returns BT_GATT_ITER_CONTINUE, and the callback gets null data at its end. The completion gets the bytes stored.
	static ResultStatus ReadCharacteristic(bt_conn *conn, ConnectionHandle connection, const RemoteCharacteristic& characteristic, std::span<uint8> buffer, CountCallback onComplete) {
		if (onComplete == nullptr || characteristic.valueHandle == 0) {
			return ResultStatus::invalidParameter;
		}

		if (!characteristic.properties.read) {
			return ResultStatus::notSupported;
		}

		if (conn == nullptr) {
			return ResultStatus::noConnection;
		}

		if (!AcquireOperation(connection, OperationKind::Read)) {
			return ResultStatus::busy;
		}

		Operation& operation = operations[connection];
		operation.readBuffer = buffer;
		operation.countCallback = onComplete;
		operation.readParams.func = OnRead;
		operation.readParams.handle_count = 1U;
		operation.readParams.single.handle = characteristic.valueHandle;
		operation.readParams.single.offset = 0;
		return StartOperation(connection, [&]() -> int {
			return bt_gatt_read(conn, &operation.readParams);
		});
	}


	// Writes the value with a response. The value must live until the callback. A value longer than one PDU is sent by the host as a
	// prepared write.
	static ResultStatus WriteCharacteristic(bt_conn *conn, ConnectionHandle connection, const RemoteCharacteristic& characteristic, std::span<const uint8> value, CompletionCallback onComplete) {
		if (onComplete == nullptr || characteristic.valueHandle == 0) {
			return ResultStatus::invalidParameter;
		}

		if (!characteristic.properties.write) {
			return ResultStatus::notSupported;
		}

		if (value.size() > maxValueSize) {
			return ResultStatus::outOfRange;
		}

		if (conn == nullptr) {
			return ResultStatus::noConnection;
		}

		if (!AcquireOperation(connection, OperationKind::Write)) {
			return ResultStatus::busy;
		}

		Operation& operation = operations[connection];
		operation.completionCallback = onComplete;
		operation.writeParams.func = OnWrite;
		operation.writeParams.handle = characteristic.valueHandle;
		operation.writeParams.offset = 0;
		operation.writeParams.data = value.data();
		operation.writeParams.length = static_cast<uint16>(value.size());
		return StartOperation(connection, [&]() -> int {
			return bt_gatt_write(conn, &operation.writeParams);
		});
	}


	// Queues the write without a response. The stack copies the value into its buffer before the call returns, so the value needs to
	// live for the call only. The call takes no operation slot. It returns outOfMemory when the pool of the ATT layer has only the host's
	// own buffer left (see BleTransmitBudget), so it does not wait for a buffer.
	static ResultStatus WriteCharacteristicWithoutResponse(bt_conn *conn, ConnectionHandle connection, const RemoteCharacteristic& characteristic, std::span<const uint8> value) {
		if (characteristic.valueHandle == 0) {
			return ResultStatus::invalidParameter;
		}

		if (!characteristic.properties.writeWithoutResponse) {
			return ResultStatus::notSupported;
		}

		if (value.size() > maxValueSize) {
			return ResultStatus::outOfRange;
		}

		if (conn == nullptr) {
			return ResultStatus::noConnection;
		}

		// The write command has no response: the largest value is the MTU less the ATT header. bt_gatt_write_without_response_cb()
		// returns -ENOMEM for a larger one, so the size is checked here (att.c, bt_att_chan_create_pdu, "MTU exceeded").
		if (value.size() > static_cast<std::size_t>(bt_gatt_get_mtu(conn) - attWriteHeaderSize)) {
			return ResultStatus::invalidParameter;
		}

		void *tag = nullptr;
		if (!BleAttBudget::Take(connection, tag)) {
			return ResultStatus::outOfMemory;
		}

		int rc = bt_gatt_write_without_response_cb(conn, characteristic.valueHandle, value.data(), static_cast<uint16>(value.size()), false, OnWriteSent, tag);
		if (rc != 0) {
			BleAttBudget::Give(tag);
		}

		return BleConversions::MapError(rc);
	}


	// Starts the notifications of the characteristic, or the indications when indicate is set. The subscription is registered before
	// the write, and it is dropped again when the write fails. The completion gets the status of the write. Notifications reach
	// characteristic.onNotify from then on, and onNotify gets the indication flag.
	static ResultStatus Subscribe(bt_conn *conn, ConnectionHandle connection, RemoteCharacteristic& characteristic, bool indicate, CompletionCallback onComplete) {
		if (onComplete == nullptr) {
			return ResultStatus::invalidParameter;
		}

		if (characteristic.clientConfigurationHandle == 0) {
			return ResultStatus::notExist;
		}

		bool supported = indicate ? characteristic.properties.indicate : characteristic.properties.notify;
		if (!supported) {
			return ResultStatus::notSupported;
		}

		if (conn == nullptr) {
			return ResultStatus::noConnection;
		}

		RemoteSubscription *subscription = AddSubscription(connection, characteristic, indicate);
		if (subscription == nullptr) {
			return ResultStatus::busy;
		}

		if (!AcquireOperation(connection, OperationKind::Subscribe)) {
			FreeSubscription(*subscription);
			return ResultStatus::busy;
		}

		Operation& operation = operations[connection];
		operation.characteristic = &characteristic;
		operation.completionCallback = onComplete;

		// bt_gatt_subscribe() adds the parameters to the host's list after the write is queued, so the call is made with the entry in
		// place. A failed call adds nothing to that list (gatt.c, bt_gatt_subscribe, the early returns).
		return StartOperation(connection, [&]() -> int {
			int rc = bt_gatt_subscribe(conn, &subscription->params);
			if (rc != 0) {
				FreeSubscription(*subscription);
			} else {
				subscription->starting = false;
			}

			return rc;
		});
	}


	// Clears the Client Characteristic Configuration, and ends the subscription whatever the status. The entry is removed from the host's
	// list first (bt_gatt_unsubscribe()), so no notification is delivered from the call on. The completion is the status of a write of
	// the configuration that the stack always answers. When the host refuses to remove the entry, the call returns the error, and the entry
	// stays listed until the connection ends (no notification is delivered meanwhile).
	static ResultStatus Unsubscribe(bt_conn *conn, ConnectionHandle connection, RemoteCharacteristic& characteristic, CompletionCallback onComplete) {
		if (onComplete == nullptr) {
			return ResultStatus::invalidParameter;
		}

		if (characteristic.clientConfigurationHandle == 0) {
			return ResultStatus::notExist;
		}

		if (conn == nullptr) {
			return ResultStatus::noConnection;
		}

		if (!AcquireOperation(connection, OperationKind::Unsubscribe)) {
			return ResultStatus::busy;
		}

		Operation& operation = operations[connection];
		operation.characteristic = &characteristic;
		operation.completionCallback = onComplete;

		RemoteSubscription *subscription = FindSubscription(connection, characteristic.valueHandle);
		if (subscription != nullptr) {
			if (subscription->ending) {
				ReleaseOperation(connection);
				return ResultStatus::busy;
			}

			System::CriticalSection(true);
			subscription->ending = true;
			subscription->retired = true;
			System::CriticalSection(false);

			int rc = bt_gatt_unsubscribe(conn, &subscription->params);
			if (rc != 0) {
				// The call may have waited for a buffer, and a connection that ended meanwhile has freed the entry.
				System::CriticalSection(true);
				if (subscription->inUse && subscription->connection == connection && subscription->characteristic == &characteristic) {
					subscription->retired = false;
				}

				System::CriticalSection(false);
				ReleaseOperation(connection);
				return BleConversions::MapError(rc);
			}
		}

		operation.configurationValue[0] = 0;
		operation.configurationValue[1] = 0;
		operation.writeParams.func = OnWrite;
		operation.writeParams.handle = characteristic.clientConfigurationHandle;
		operation.writeParams.offset = 0;
		operation.writeParams.data = operation.configurationValue;
		operation.writeParams.length = 2;
		return StartOperation(connection, [&]() -> int {
			return bt_gatt_write(conn, &operation.writeParams);
		});
	}


	// Called by the adapter when the connection has ended, after the host has answered its requests and removed its subscriptions, and
	// before the Disconnected event. It frees what the host has not answered: an operation is completed with noConnection, and the
	// subscription entries are freed. The host answers before this call, so nothing is left in the normal case.
	static void ConnectionEnded(ConnectionHandle connection) {
		if (connection >= maxOperations) {
			return;
		}

		Operation& operation = operations[connection];
		if (operation.kind != OperationKind::None && !operation.starting) {
			CountCallback countCompletion = operation.countCallback;
			CompletionCallback completion = operation.completionCallback;
			uint16 count = operation.count;
			ReleaseOperation(connection);
			if (countCompletion != nullptr) {
				countCompletion(ResultStatus::noConnection, count);
			}

			if (completion != nullptr) {
				completion(ResultStatus::noConnection);
			}
		}

		for (RemoteSubscription& subscription : subscriptions) {
			if (subscription.inUse && !subscription.starting && subscription.connection == connection) {
				FreeSubscription(subscription);
			}
		}
	}


	// Called when the adapter stops in the host's own thread. The host then answers the requests of the connection only after the stop has
	// returned. The operation completes with noConnection now, and nothing of the application is used any more. The structures that the host
	// refers to stay in place: its answers free them, and ConnectionEnded() frees the rest.
	static void Abandon(ConnectionHandle connection) {
		if (connection >= maxOperations) {
			return;
		}

		for (RemoteSubscription& subscription : subscriptions) {
			if (subscription.inUse && !subscription.starting && subscription.connection == connection) {
				subscription.ending = true;
				subscription.characteristic = nullptr;
			}
		}

		Operation& operation = operations[connection];
		if (operation.starting) {
			return;
		}

		CountCallback countCompletion = operation.countCallback;
		CompletionCallback completion = operation.completionCallback;
		uint16 count = operation.count;
		operation.countCallback = nullptr;
		operation.completionCallback = nullptr;
		operation.count = 0;
		operation.services = {};
		operation.characteristics = {};
		operation.descriptors = {};
		operation.readBuffer = {};
		operation.characteristic = nullptr;

		if (countCompletion != nullptr) {
			countCompletion(ResultStatus::noConnection, count);
		}

		if (completion != nullptr) {
			completion(ResultStatus::noConnection);
		}
	}


private:
	// The host calls this for each notification and indication, and once with null data when the subscription is removed (gatt.c,
	// gatt_sub_remove and gatt_write_ccc_rsp). A removal completes the subscription that waits for it, or frees a retired entry.
	static uint8 OnNotify(bt_conn *conn, bt_gatt_subscribe_params *params, const void *data, uint16 length) {
		RemoteSubscription *subscription = FindSubscription(params);
		if (subscription == nullptr) {
			return BT_GATT_ITER_STOP;
		}

		if (data == nullptr) {
			if (subscription->retired) {
				FreeSubscription(*subscription);
				return BT_GATT_ITER_CONTINUE;
			}

			ConnectionHandle connection = subscription->connection;
			Operation& operation = operations[connection];
			bool completes = operation.completionWaiting && (operation.characteristic == subscription->characteristic);
			ResultStatus status = operation.pendingStatus;
			CompletionCallback completion = operation.completionCallback;
			FreeSubscription(*subscription);
			if (completes) {
				ReleaseOperation(connection);
				if (completion != nullptr) {
					completion(status);
				}
			}

			return BT_GATT_ITER_CONTINUE;
		}

		if (subscription->ending || subscription->characteristic == nullptr || subscription->characteristic->onNotify == nullptr) {
			return BT_GATT_ITER_CONTINUE;
		}

		bool indication = (subscription->params.value == BT_GATT_CCC_INDICATE);
		subscription->characteristic->onNotify(bt_conn_index(conn), std::span<const uint8>(static_cast<const uint8 *>(data), length), indication);
		return BT_GATT_ITER_CONTINUE;
	}


	// The host's answer to a subscription request, and to the clear request of an unsubscription. The answer to a failed subscription is
	// followed by the host's removal with a null notification, so its completion waits for that call. A retired entry is not listed, so
	// the host's failure answer is its last call: the entry is freed here. A successful answer of a retired entry is followed by its
	// removal notification, which frees it.
	static void OnSubscribed(bt_conn *conn, uint8 error, bt_gatt_subscribe_params *params) {
		RemoteSubscription *subscription = FindSubscription(params);
		if (subscription == nullptr) {
			return;
		}

		if (subscription->retired) {
			if (error != 0) {
				FreeSubscription(*subscription);
			}

			return;
		}

		ConnectionHandle connection = subscription->connection;
		Operation& operation = operations[connection];
		if (operation.kind != OperationKind::Subscribe) {
			return;
		}

		ResultStatus status = ResolveStatus(conn, error);
		if (status == ResultStatus::ok) {
			CompletionCallback completion = operation.completionCallback;
			ReleaseOperation(connection);
			if (completion != nullptr) {
				completion(status);
			}

			return;
		}

		System::CriticalSection(true);
		subscription->ending = true;
		System::CriticalSection(false);
		operation.pendingStatus = status;
		operation.completionWaiting = true;
	}


	// Called in the sent path of the stack, with the tag of the buffer. The host does not call it for a write that is pending when its
	// connection ends (att.c, att_on_sent_cb), and then the budget starts again.
	static void OnWriteSent(bt_conn *conn, void *tag) {
		(void)conn;
		BleAttBudget::Give(tag);
	}


	// A discovery callback with null attribute ends the discovery. The host gives no error code with it: a peer's error and the end of
	// the table look the same (gatt.c, gatt_find_type_rsp, the done label). A discovery that ends while the connection is not connected is
	// noConnection, and otherwise the completion reports ok or bufferOverflow.
	static uint8 OnDiscoverService(bt_conn *conn, const bt_gatt_attr *attr, bt_gatt_discover_params *params) {
		(void)params;
		ConnectionHandle connection = bt_conn_index(conn);
		Operation& operation = operations[connection];
		if (attr == nullptr) {
			FinishCount(conn, connection);
			return BT_GATT_ITER_CONTINUE;
		}

		if (operation.count >= operation.services.size()) {
			operation.overflow = true;
			return BT_GATT_ITER_CONTINUE;
		}

		const bt_gatt_service_val *value = static_cast<const bt_gatt_service_val *>(attr->user_data);
		RemoteService& entry = operation.services[operation.count];
		entry.uuid = ToUuid(value->uuid);
		entry.startHandle = attr->handle;
		entry.endHandle = value->end_handle;
		operation.count++;
		return BT_GATT_ITER_CONTINUE;
	}


	// Each characteristic ends where the next one's declaration begins. Once the span is full, the last stored entry keeps the end of the
	// first characteristic that did not fit (the same as the ESP32 port).
	static uint8 OnDiscoverCharacteristic(bt_conn *conn, const bt_gatt_attr *attr, bt_gatt_discover_params *params) {
		(void)params;
		ConnectionHandle connection = bt_conn_index(conn);
		Operation& operation = operations[connection];
		if (attr == nullptr) {
			if (!operation.overflow && operation.count > 0) {
				operation.characteristics[static_cast<std::size_t>(operation.count - 1U)].endHandle = operation.serviceEndHandle;
			}

			FinishCount(conn, connection);
			return BT_GATT_ITER_CONTINUE;
		}

		if (operation.overflow) {
			return BT_GATT_ITER_CONTINUE;
		}

		if (operation.count > 0) {
			operation.characteristics[static_cast<std::size_t>(operation.count - 1U)].endHandle = static_cast<uint16>(attr->handle - 1U);
		}

		if (operation.count >= operation.characteristics.size()) {
			operation.overflow = true;
			return BT_GATT_ITER_CONTINUE;
		}

		const bt_gatt_chrc *value = static_cast<const bt_gatt_chrc *>(attr->user_data);
		RemoteCharacteristic& entry = operation.characteristics[operation.count];
		entry.uuid = ToUuid(value->uuid);
		entry.properties = ToProperties(value->properties);
		entry.declarationHandle = attr->handle;
		entry.valueHandle = value->value_handle;
		entry.endHandle = operation.serviceEndHandle;
		entry.clientConfigurationHandle = 0;
		operation.count++;
		return BT_GATT_ITER_CONTINUE;
	}


	// The Client Characteristic Configuration is recorded on the characteristic even when the span has no room for its entry, so a
	// subscription still finds it.
	static uint8 OnDiscoverDescriptor(bt_conn *conn, const bt_gatt_attr *attr, bt_gatt_discover_params *params) {
		(void)params;
		ConnectionHandle connection = bt_conn_index(conn);
		Operation& operation = operations[connection];
		if (attr == nullptr) {
			FinishCount(conn, connection);
			return BT_GATT_ITER_CONTINUE;
		}

		if (operation.characteristic != nullptr && bt_uuid_cmp(attr->uuid, BT_UUID_GATT_CCC) == 0) {
			operation.characteristic->clientConfigurationHandle = attr->handle;
		}

		if (operation.count >= operation.descriptors.size()) {
			operation.overflow = true;
			return BT_GATT_ITER_CONTINUE;
		}

		RemoteDescriptor& entry = operation.descriptors[operation.count];
		entry.uuid = ToUuid(attr->uuid);
		entry.handle = attr->handle;
		operation.count++;
		return BT_GATT_ITER_CONTINUE;
	}


	// The host calls this with each part of the value, and once with null data at the end. It asks for the next part as long as the parts are
	// full (gatt.c, gatt_read_rsp), so the read ends here when the value is longer than the buffer or than the protocol allows: a peer
	// cannot keep it running. The host calls nothing more after BT_GATT_ITER_STOP.
	static uint8 OnRead(bt_conn *conn, uint8 error, bt_gatt_read_params *params, const void *data, uint16 length) {
		(void)params;
		ConnectionHandle connection = bt_conn_index(conn);
		Operation& operation = operations[connection];
		if (data == nullptr) {
			// A value that fills its last part exactly makes the host ask for one more. A peer that answers with "attribute not long" or
			// "invalid offset" in place of an empty part has sent the whole value.
			bool pastTheEnd = operation.count > 0 && (error == BT_ATT_ERR_ATTRIBUTE_NOT_LONG || error == BT_ATT_ERR_INVALID_OFFSET);
			CompleteCount(connection, pastTheEnd ? ResultStatus::ok : ResolveStatus(conn, error));
			return BT_GATT_ITER_CONTINUE;
		}

		std::size_t capacity = (operation.readBuffer.size() < maxValueSize) ? operation.readBuffer.size() : maxValueSize;
		std::size_t room = capacity - operation.count;
		std::size_t copied = (length < room) ? length : room;
		if (copied > 0) {
			std::memcpy(&operation.readBuffer[operation.count], data, copied);
			operation.count = static_cast<uint16>(operation.count + copied);
		}

		if (length > room) {
			CompleteCount(connection, ResultStatus::bufferOverflow);
			return BT_GATT_ITER_STOP;
		}

		return BT_GATT_ITER_CONTINUE;
	}


	static void OnWrite(bt_conn *conn, uint8 error, bt_gatt_write_params *params) {
		(void)params;
		ConnectionHandle connection = bt_conn_index(conn);
		Operation& operation = operations[connection];
		ResultStatus status = ResolveStatus(conn, error);
		CompletionCallback completion = operation.completionCallback;
		if (operation.kind == OperationKind::Unsubscribe) {
			FreeRetired(connection, operation.writeParams.handle);
		}

		ReleaseOperation(connection);
		if (completion != nullptr) {
			completion(status);
		}
	}


	// Takes the slot of the connection for the operation. False while the connection has an operation.
	static bool AcquireOperation(ConnectionHandle connection, OperationKind kind) {
		if (connection >= maxOperations) {
			return false;
		}

		bool acquired = false;
		System::CriticalSection(true);
		if (operations[connection].kind == OperationKind::None) {
			operations[connection].kind = kind;
			operations[connection].starting = true;
			acquired = true;
		}

		System::CriticalSection(false);
		return acquired;
	}


	// Frees the slot. Its callbacks and buffers are cleared, so the next operation of the connection starts from nothing.
	static void ReleaseOperation(ConnectionHandle connection) {
		System::CriticalSection(true);
		operations[connection] = Operation();
		System::CriticalSection(false);
	}


	// Makes the host call that begins an operation, and returns its status. The scheduler is locked for it, so no other thread runs between
	// the moment when the host takes the request and the end of the start. A completion, the end of the connection and a stop therefore find
	// the operation either as starting, and then the host refuses it, or as started. The call may wait for a buffer of the host, which lets
	// other threads run, but only before the host takes the request. A refused call frees the slot, since its callback never runs.
	template<typename HostCall>
	static ResultStatus StartOperation(ConnectionHandle connection, HostCall hostCall) {
		k_sched_lock();
		int rc = hostCall();
		if (rc != 0) {
			ReleaseOperation(connection);
		} else {
			operations[connection].starting = false;
		}

		k_sched_unlock();
		return BleConversions::MapError(rc);
	}


	// Runs the count callback of a discovery that has ended. Its status is noConnection when the connection is gone.
	static void FinishCount(bt_conn *conn, ConnectionHandle connection) {
		Operation& operation = operations[connection];
		ResultStatus status = ResultStatus::ok;
		if (!IsConnected(conn)) {
			status = ResultStatus::noConnection;
		} else if (operation.overflow) {
			status = ResultStatus::bufferOverflow;
		}

		CompleteCount(connection, status);
	}


	// Ends an operation with a count: the slot is free before the completion runs.
	static void CompleteCount(ConnectionHandle connection, ResultStatus status) {
		CountCallback completion = operations[connection].countCallback;
		uint16 count = operations[connection].count;
		ReleaseOperation(connection);
		if (completion != nullptr) {
			completion(status, count);
		}
	}


	// Maps the error of a host callback. noConnection when the connection is no longer connected, otherwise the ATT error with the
	// mapping of the ESP32 port (esp32 BleAdapterESP.h, MapCompletion). Zero is ok.
	static ResultStatus ResolveStatus(const bt_conn *conn, uint8 error) {
		if (error == 0) {
			return ResultStatus::ok;
		}

		if (!IsConnected(conn)) {
			return ResultStatus::noConnection;
		}

		switch (error) {
			case BT_ATT_ERR_ATTRIBUTE_NOT_FOUND:
				return ResultStatus::notExist;

			case BT_ATT_ERR_READ_NOT_PERMITTED:
			case BT_ATT_ERR_WRITE_NOT_PERMITTED:
				return ResultStatus::accessError;

			case BT_ATT_ERR_AUTHENTICATION:
			case BT_ATT_ERR_AUTHORIZATION:
			case BT_ATT_ERR_INSUFFICIENT_ENCRYPTION:
				return ResultStatus::authenticationFailed;

			default:
				return ResultStatus::error;
		}
	}


	static bool IsConnected(const bt_conn *conn) {
		bt_conn_info info = {};
		if (bt_conn_get_info(conn, &info) != 0) {
			return false;
		}

		return info.state == BT_CONN_STATE_CONNECTED;
	}


	static BleAdapter::Uuid ToUuid(const bt_uuid *uuid) {
		BleAdapter::Uuid result;
		if (uuid->type == BT_UUID_TYPE_16) {
			result = BleAdapter::Uuid(BT_UUID_16(uuid)->val);
		} else if (uuid->type == BT_UUID_TYPE_128) {
			const bt_uuid_128 *full = BT_UUID_128(uuid);
			for (uint8 index = 0; index < BleAdapter::Uuid::maxSize; index++) {
				result.bytes[index] = full->val[BleAdapter::Uuid::maxSize - 1U - index];
			}

			result.size = BleAdapter::Uuid::maxSize;
		}

		return result;
	}


	static BleAdapter::Properties ToProperties(uint8 flags) {
		BleAdapter::Properties result;
		result.read = (flags & BT_GATT_CHRC_READ) != 0;
		result.write = (flags & BT_GATT_CHRC_WRITE) != 0;
		result.writeWithoutResponse = (flags & BT_GATT_CHRC_WRITE_WITHOUT_RESP) != 0;
		result.notify = (flags & BT_GATT_CHRC_NOTIFY) != 0;
		result.indicate = (flags & BT_GATT_CHRC_INDICATE) != 0;
		return result;
	}


	// Finds the entry with the parameters the host reports. A retired entry is found too, since the host still reports it.
	static RemoteSubscription *FindSubscription(const bt_gatt_subscribe_params *params) {
		for (RemoteSubscription& subscription : subscriptions) {
			if (subscription.inUse && (&subscription.params == params)) {
				return &subscription;
			}
		}

		return nullptr;
	}


	// Finds the listed subscription of the characteristic on the connection. A retired entry is not listed, so it does not count.
	static RemoteSubscription *FindSubscription(ConnectionHandle connection, uint16 valueHandle) {
		for (RemoteSubscription& subscription : subscriptions) {
			if (subscription.inUse && !subscription.retired && (subscription.connection == connection) && (subscription.params.value_handle == valueHandle)) {
				return &subscription;
			}
		}

		return nullptr;
	}


	// The entry of a new subscription, with the parameters that the host reads. nullptr when the characteristic is subscribed or being
	// subscribed on the connection, or when the table is full.
	static RemoteSubscription *AddSubscription(ConnectionHandle connection, RemoteCharacteristic& characteristic, bool indicate) {
		RemoteSubscription *result = nullptr;
		System::CriticalSection(true);
		if (FindSubscription(connection, characteristic.valueHandle) == nullptr) {
			for (RemoteSubscription& subscription : subscriptions) {
				if (!subscription.inUse) {
					subscription.inUse = true;
					subscription.starting = true;
					subscription.ending = false;
					subscription.retired = false;
					subscription.connection = connection;
					subscription.characteristic = &characteristic;
					subscription.params = bt_gatt_subscribe_params();
					subscription.params.notify = OnNotify;
					subscription.params.subscribe = OnSubscribed;
					subscription.params.value_handle = characteristic.valueHandle;
					subscription.params.ccc_handle = characteristic.clientConfigurationHandle;
					subscription.params.value = indicate ? BT_GATT_CCC_INDICATE : BT_GATT_CCC_NOTIFY;

					// A volatile subscription ends with its connection: the host removes it from its list at the disconnect, and
					// the next connection subscribes again (gatt.c, remove_subscriptions).
					atomic_set_bit(subscription.params.flags, BT_GATT_SUBSCRIBE_FLAG_VOLATILE);
					result = &subscription;
					break;
				}
			}
		}

		System::CriticalSection(false);
		return result;
	}


	// The clear request of the adapter has its answer, and the one that the host sent before it too. When the peer refused the host's request
	// and had no other subscription, the host called nothing (gatt.c, gatt_write_ccc_rsp, the lookup of the record), so the retired entry
	// is freed here. An entry whose request still runs stays: it is freed by the host's answer or by the end of the connection.
	static void FreeRetired(ConnectionHandle connection, uint16 configurationHandle) {
		for (RemoteSubscription& subscription : subscriptions) {
			if (subscription.inUse
				&& subscription.retired
				&& subscription.connection == connection
				&& subscription.params.ccc_handle == configurationHandle
				&& !atomic_test_bit(subscription.params.flags, BT_GATT_SUBSCRIBE_FLAG_WRITE_PENDING)) {
				FreeSubscription(subscription);
			}
		}
	}


	static void FreeSubscription(RemoteSubscription& subscription) {
		System::CriticalSection(true);
		subscription = RemoteSubscription();
		System::CriticalSection(false);
	}
};


inline BleGattClient::Operation BleGattClient::operations[BleGattClient::maxOperations];
inline BleGattClient::RemoteSubscription BleGattClient::subscriptions[BleGattClient::maxRemoteSubscriptions];
#endif
