#include <VHAL.h>
#include <esp_bt.h>
#include <esp_random.h>
#include <nvs_flash.h>
#include <nimble/nimble_port.h>
#include <nimble/nimble_port_freertos.h>
#include <host/ble_att.h>
#include <host/ble_gap.h>
#include <host/ble_gatt.h>
#include <host/ble_hs.h>
#include <host/ble_hs_adv.h>
#include <host/ble_hs_id.h>
#include <host/ble_hs_mbuf.h>
#include <host/ble_sm.h>
#include <host/ble_store.h>
#include <os/os_mbuf.h>
#include <services/gap/ble_svc_gap.h>
#include <services/gatt/ble_svc_gatt.h>
#include <Adapter/Port/ESP32/Common/BleAdapterESP.h>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <span>
#include <string>
#include <vector>


// Host tests of the central role, the GATT client and the listener list of the ESP32 BLE adapter, against the NimBLE stand-ins in
// shim/. A connect call keeps its callback, and a test delivers the peer's events through it. A GATT client call keeps its callback
// and argument in bleStubProcedure, and a test completes the procedure through them, the way the host task does.


namespace {


int failureCount = 0;


void ExpectTrue(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestBLECentral.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define BLE_TRUE(condition) ExpectTrue((condition), #condition, __LINE__)


// What a completion callback received.
struct Completion {
	bool called = false;
	ResultStatus status = ResultStatus::error;
	uint16 count = 0;
};


// The nodes of a dispatch test and what their callbacks counted.
struct DispatchScene {
	BleAdapterESP *ble = nullptr;
	BleAdapter::EventListener first;
	BleAdapter::EventListener second;
	BleAdapter::EventListener third;
	int firstCount = 0;
	int secondCount = 0;
	int thirdCount = 0;
	bool linkedDuringEvent = false;
};


// What the notification callback of a characteristic received last.
struct Received {
	int count = 0;
	BleAdapter::ConnectionHandle connection = 0;
	bool indication = false;
	std::vector<uint8> value;
};


void ResetStub() {
	espStubCallLog.clear();
	espStubFailCall.clear();
	bleStubControllerUp = false;
	bleStubStopCalled = false;
	bleStubHostTask = nullptr;
	bleStubSyncOnStart = true;
	bleStubCharacteristics.clear();
	bleStubDescriptors.clear();
	bleStubGapCallback = nullptr;
	bleStubGapArgument = nullptr;
	bleStubConnectActive = false;
	bleStubProcedure = BleStubProcedure();
	System::tickLow = 0;
	System::rtosDelayMsHandle = nullptr;
}


// The teardown waits for the host task to leave nimble_port_run(). The wait runs the host task, so the wait really waits.
void InstallExitOnWait() {
	System::rtosDelayMsHandle = [](uint32 delay) -> bool {
		if (!bleStubStopCalled) {
			System::tickLow = System::tickLow + delay;
			return true;
		}

		EspStubLog("wait");
		System::tickLow = System::tickLow + delay;
		if (bleStubHostTask != nullptr) {
			TaskFunction_t task = bleStubHostTask;
			task(nullptr);
		}

		return true;
	};
}


// Starts the radio with an empty GATT table, so the host syncs and the connect and GATT calls are accepted.
void StartRadio(BleAdapterESP& ble) {
	BLE_TRUE(ble.SetParameters(BleAdapter::Parameters()) == ResultStatus::ok);
}


// The peer 11:22:33:44:55:66, public.
BleAdapter::Address PeerAddress() {
	BleAdapter::Address peer;
	for (uint8 i = 0; i < MacAddress::size; i++) {
		peer.address.bytes[i] = static_cast<uint8>(0x11 * (i + 1));
	}

	peer.type = BleAdapter::AddressType::Public;
	return peer;
}


// A NimBLE status record with the given status and no handle.
ble_gatt_error Status(int status) {
	ble_gatt_error error = {};
	error.status = static_cast<uint16_t>(status);
	return error;
}


// Ends the connect attempt with a GAP connect event, as the host task reports it. The stand-in's attempt flag is cleared first.
void EndAttempt(int status, uint16 connection) {
	bleStubConnectActive = false;
	BLE_TRUE(bleStubGapCallback != nullptr);
	if (bleStubGapCallback == nullptr) {
		return;
	}

	ble_gap_event event = {};
	event.type = BLE_GAP_EVENT_CONNECT;
	event.connect.status = status;
	event.connect.conn_handle = connection;
	bleStubGapCallback(&event, bleStubGapArgument);
}


// Delivers a notification of a connection. NimBLE hands the mbuf over, and frees it after the callback.
void DeliverNotification(uint16 connection, uint16 valueHandle, const std::vector<uint8_t>& bytes, bool indication) {
	BLE_TRUE(bleStubGapCallback != nullptr);
	if (bleStubGapCallback == nullptr) {
		return;
	}

	os_mbuf *packet = ble_hs_mbuf_from_flat(bytes.data(), static_cast<uint16_t>(bytes.size()));
	ble_gap_event event = {};
	event.type = BLE_GAP_EVENT_NOTIFY_RX;
	event.notify_rx.om = packet;
	event.notify_rx.attr_handle = valueHandle;
	event.notify_rx.conn_handle = connection;
	event.notify_rx.indication = indication ? 1 : 0;
	bleStubGapCallback(&event, bleStubGapArgument);
	delete packet;
}


void DeliverDisconnect(uint16 connection) {
	ble_gap_event event = {};
	event.type = BLE_GAP_EVENT_DISCONNECT;
	event.disconnect.conn.conn_handle = connection;
	bleStubGapCallback(&event, bleStubGapArgument);
}


// Answers a read with one part of the value. Returns what the adapter tells NimBLE: 0 goes on, anything else ends the read.
int DeliverPart(const std::vector<uint8_t>& bytes) {
	os_mbuf *packet = ble_hs_mbuf_from_flat(bytes.data(), static_cast<uint16_t>(bytes.size()));
	ble_gatt_attr attribute = {};
	attribute.handle = bleStubProcedure.startHandle;
	attribute.om = packet;
	ble_gatt_error noError = Status(0);
	int result = bleStubProcedure.attributeCallback(bleStubProcedure.connection, &noError, &attribute, bleStubProcedure.callbackArgument);
	delete packet;
	return result;
}


void DeliverEndOfRead(int status) {
	ble_gatt_error error = Status(status);
	bleStubProcedure.attributeCallback(bleStubProcedure.connection, &error, nullptr, bleStubProcedure.callbackArgument);
}


// A connect attempt that the timeout ends fires ConnectFailed, and a cancelled one fires ConnectCancelled. Neither has a connection.
// A second attempt while one runs is busy, and a bad timeout is refused before the stack is called.
void TestConnectStartsAttemptAndReportsConnected() {
	ResetStub();
	InstallExitOnWait();
	BleAdapterESP ble;
	StartRadio(ble);

	std::vector<BleAdapter::Event> events;
	std::vector<uint16> connections;
	ble.onEvent = [&events, &connections](BleAdapter::Event event, BleAdapter::ConnectionHandle connection) {
		events.push_back(event);
		connections.push_back(connection);
	};

	BleAdapter::ConnectConfig config;
	config.timeoutMs = 5000;
	BLE_TRUE(ble.Connect(PeerAddress(), config) == ResultStatus::ok);
	BLE_TRUE(bleStubConnectActive);
	BLE_TRUE(bleStubConnectPeer.type == BLE_ADDR_PUBLIC);
	BLE_TRUE(bleStubConnectPeer.val[0] == 0x66);
	BLE_TRUE(bleStubConnectPeer.val[5] == 0x11);
	BLE_TRUE(bleStubConnectDurationMs == 5000);
	BLE_TRUE(bleStubConnectOwnAddressType == BLE_OWN_ADDR_PUBLIC);
	BLE_TRUE(bleStubGapCallback != nullptr);
	BLE_TRUE(bleStubGapArgument == &ble);

	EndAttempt(0, 5);
	BLE_TRUE(events.size() == 1);
	if (events.size() == 1) {
		BLE_TRUE(events[0] == BleAdapter::Event::Connected);
		BLE_TRUE(connections[0] == 5);
	}
}


void TestConnectFailureTimeoutAndCancelEvents() {
	ResetStub();
	InstallExitOnWait();
	BleAdapterESP ble;
	StartRadio(ble);

	std::vector<BleAdapter::Event> events;
	std::vector<uint16> connections;
	ble.onEvent = [&events, &connections](BleAdapter::Event event, BleAdapter::ConnectionHandle connection) {
		events.push_back(event);
		connections.push_back(connection);
	};

	// The timeout reports BLE_HS_ETIMEOUT (ble_gap.c:1165).
	BLE_TRUE(ble.Connect(PeerAddress(), BleAdapter::ConnectConfig()) == ResultStatus::ok);
	EndAttempt(BLE_HS_ETIMEOUT, BLE_HS_CONN_HANDLE_NONE);
	BLE_TRUE(events.size() == 1);
	if (events.size() == 1) {
		BLE_TRUE(events[0] == BleAdapter::Event::ConnectFailed);
		BLE_TRUE(connections[0] == BleAdapter::invalidConnection);
	}

	// CancelConnect() calls ble_gap_conn_cancel(), and the cancelled attempt reports BLE_HS_EAPP (ble_gap.c:1158-1170).
	BLE_TRUE(ble.Connect(PeerAddress(), BleAdapter::ConnectConfig()) == ResultStatus::ok);
	BLE_TRUE(ble.CancelConnect() == ResultStatus::ok);
	BLE_TRUE(std::find(espStubCallLog.begin(), espStubCallLog.end(), std::string("ble_gap_conn_cancel")) != espStubCallLog.end());
	EndAttempt(BLE_HS_EAPP, BLE_HS_CONN_HANDLE_NONE);
	BLE_TRUE(events.size() == 2);
	if (events.size() == 2) {
		BLE_TRUE(events[1] == BleAdapter::Event::ConnectCancelled);
	}

	// With no attempt running, a cancel has nothing to do.
	BLE_TRUE(ble.CancelConnect() == ResultStatus::ok);
}


// NimBLE reports a connection of the central role only after the first exchange. One that ends before that comes as a disconnect alone:
// the attempt has failed, and no Disconnected is raised for a connection that nobody has heard of.
void TestConnectionThatEndsBeforeItWasReported() {
	ResetStub();
	InstallExitOnWait();
	BleAdapterESP ble;
	StartRadio(ble);

	std::vector<BleAdapter::Event> events;
	std::vector<uint16> connections;
	ble.onEvent = [&events, &connections](BleAdapter::Event event, BleAdapter::ConnectionHandle connection) {
		events.push_back(event);
		connections.push_back(connection);
	};

	BLE_TRUE(ble.Connect(PeerAddress(), BleAdapter::ConnectConfig()) == ResultStatus::ok);
	bleStubConnectActive = false;
	DeliverDisconnect(5);
	BLE_TRUE(events == std::vector<BleAdapter::Event>({ BleAdapter::Event::ConnectFailed }));
	BLE_TRUE(connections == std::vector<uint16>({ BleAdapter::invalidConnection }));

	// The next attempt succeeds, and its end is reported once.
	BLE_TRUE(ble.Connect(PeerAddress(), BleAdapter::ConnectConfig()) == ResultStatus::ok);
	EndAttempt(0, 5);
	DeliverDisconnect(5);
	DeliverDisconnect(5);
	BLE_TRUE(events == std::vector<BleAdapter::Event>({ BleAdapter::Event::ConnectFailed, BleAdapter::Event::Connected, BleAdapter::Event::Disconnected }));
}


void TestConnectRefusesBadTimeoutAndSecondAttempt() {
	ResetStub();
	InstallExitOnWait();
	BleAdapterESP ble;
	StartRadio(ble);

	BleAdapter::ConnectConfig zero;
	zero.timeoutMs = 0;
	BLE_TRUE(ble.Connect(PeerAddress(), zero) == ResultStatus::invalidParameter);

	BleAdapter::ConnectConfig tooLong;
	tooLong.timeoutMs = BleAdapter::maxConnectTimeoutMs + 1;
	BLE_TRUE(ble.Connect(PeerAddress(), tooLong) == ResultStatus::invalidParameter);
	BLE_TRUE(!bleStubConnectActive);

	BleAdapter::ConnectConfig limit;
	limit.timeoutMs = BleAdapter::maxConnectTimeoutMs;
	BLE_TRUE(ble.Connect(PeerAddress(), limit) == ResultStatus::ok);
	BLE_TRUE(ble.Connect(PeerAddress(), limit) == ResultStatus::busy);
}


// Both listeners and onEvent get each event, onEvent first. A disconnect reaches them through the same path.
void TestListenersAndOnEventReceiveEachEvent() {
	ResetStub();
	InstallExitOnWait();
	BleAdapterESP ble;
	StartRadio(ble);

	int onEventCount = 0;
	int firstCount = 0;
	int secondCount = 0;
	BleAdapter::EventListener first;
	BleAdapter::EventListener second;

	ble.onEvent = [&onEventCount](BleAdapter::Event /*event*/, BleAdapter::ConnectionHandle /*connection*/) {
		onEventCount++;
	};

	first.onEvent = [&firstCount](BleAdapter::Event /*event*/, BleAdapter::ConnectionHandle /*connection*/) {
		firstCount++;
	};

	second.onEvent = [&secondCount](BleAdapter::Event /*event*/, BleAdapter::ConnectionHandle /*connection*/) {
		secondCount++;
	};

	BLE_TRUE(ble.AddEventListener(first) == ResultStatus::ok);
	BLE_TRUE(ble.AddEventListener(second) == ResultStatus::ok);

	BLE_TRUE(ble.Connect(PeerAddress(), BleAdapter::ConnectConfig()) == ResultStatus::ok);
	EndAttempt(0, 5);
	BLE_TRUE(onEventCount == 1);
	BLE_TRUE(firstCount == 1);
	BLE_TRUE(secondCount == 1);

	ble_gap_event disconnect = {};
	disconnect.type = BLE_GAP_EVENT_DISCONNECT;
	disconnect.disconnect.conn.conn_handle = 5;
	bleStubGapCallback(&disconnect, bleStubGapArgument);
	BLE_TRUE(onEventCount == 2);
	BLE_TRUE(firstCount == 2);
	BLE_TRUE(secondCount == 2);

	BLE_TRUE(ble.RemoveEventListener(first) == ResultStatus::ok);
	BLE_TRUE(ble.RemoveEventListener(second) == ResultStatus::ok);
}


// A listener that removes another during an event stops it for that event, and the removed node stays linked until the event ends.
// A listener that removes itself is called once. A removal outside an event takes effect at once.
void TestListenerRemovedDuringDispatchIsSkipped() {
	ResetStub();
	InstallExitOnWait();
	BleAdapterESP ble;
	StartRadio(ble);

	// The callbacks capture one pointer to this context, since a Callback::Function holds 16 bytes of callable.
	DispatchScene scene;
	scene.ble = &ble;

	scene.first.onEvent = [&scene](BleAdapter::Event /*event*/, BleAdapter::ConnectionHandle /*connection*/) {
		scene.firstCount++;
		if (scene.firstCount == 1) {
			BLE_TRUE(scene.ble->RemoveEventListener(scene.second) == ResultStatus::ok);
			scene.linkedDuringEvent = scene.second.IsLinked();
		}
	};

	scene.second.onEvent = [&scene](BleAdapter::Event /*event*/, BleAdapter::ConnectionHandle /*connection*/) {
		scene.secondCount++;
	};

	scene.third.onEvent = [&scene](BleAdapter::Event /*event*/, BleAdapter::ConnectionHandle /*connection*/) {
		scene.thirdCount++;
		BLE_TRUE(scene.ble->RemoveEventListener(scene.third) == ResultStatus::ok);
	};

	BLE_TRUE(ble.AddEventListener(scene.first) == ResultStatus::ok);
	BLE_TRUE(ble.AddEventListener(scene.second) == ResultStatus::ok);
	BLE_TRUE(ble.AddEventListener(scene.third) == ResultStatus::ok);

	BLE_TRUE(ble.Connect(PeerAddress(), BleAdapter::ConnectConfig()) == ResultStatus::ok);
	EndAttempt(0, 5);
	BLE_TRUE(scene.firstCount == 1);
	BLE_TRUE(scene.secondCount == 0);
	BLE_TRUE(scene.thirdCount == 1);
	BLE_TRUE(scene.linkedDuringEvent);
	BLE_TRUE(!scene.second.IsLinked());
	BLE_TRUE(!scene.third.IsLinked());
	BLE_TRUE(scene.first.IsLinked());

	EndAttempt(0, 6);
	BLE_TRUE(scene.firstCount == 2);
	BLE_TRUE(scene.secondCount == 0);
	BLE_TRUE(scene.thirdCount == 1);

	BLE_TRUE(ble.RemoveEventListener(scene.first) == ResultStatus::ok);
	BLE_TRUE(ble.RemoveEventListener(scene.first) == ResultStatus::notExist);
}


// Each service of the peer is stored in the span, and the end of the search completes with the count.
void TestDiscoverServicesCompletesWithEntries() {
	ResetStub();
	InstallExitOnWait();
	BleAdapterESP ble;
	StartRadio(ble);

	BleAdapter::RemoteService services[4] = {};
	Completion done;
	BLE_TRUE(ble.DiscoverServices(9, services, [&done](ResultStatus status, uint16 count) {
		done.called = true;
		done.status = status;
		done.count = count;
	}) == ResultStatus::ok);
	BLE_TRUE(std::strcmp(bleStubProcedure.name, "ble_gattc_disc_all_svcs") == 0);
	BLE_TRUE(bleStubProcedure.connection == 9);

	ble_gatt_error noError = Status(0);
	ble_gatt_error endOfTable = Status(BLE_HS_EDONE);
	ble_gatt_svc battery = {};
	battery.start_handle = 1;
	battery.end_handle = 5;
	battery.uuid.u16.u.type = BLE_UUID_TYPE_16;
	battery.uuid.u16.value = 0x180F;
	ble_gatt_svc custom = {};
	custom.start_handle = 6;
	custom.end_handle = 9;
	custom.uuid.u128.u.type = BLE_UUID_TYPE_128;
	for (uint8 i = 0; i < 16; i++) {
		custom.uuid.u128.value[i] = static_cast<uint8_t>(15 - i);
	}

	bleStubProcedure.discoverServiceCallback(9, &noError, &battery, bleStubProcedure.callbackArgument);
	bleStubProcedure.discoverServiceCallback(9, &noError, &custom, bleStubProcedure.callbackArgument);
	bleStubProcedure.discoverServiceCallback(9, &endOfTable, nullptr, bleStubProcedure.callbackArgument);

	BLE_TRUE(done.called);
	BLE_TRUE(done.status == ResultStatus::ok);
	BLE_TRUE(done.count == 2);
	BLE_TRUE(services[0].uuid == BleAdapter::Uuid(0x180F));
	BLE_TRUE(services[0].startHandle == 1);
	BLE_TRUE(services[0].endHandle == 5);
	BLE_TRUE(services[1].uuid.size == BleAdapter::Uuid::maxSize);
	BLE_TRUE(services[1].uuid.bytes[0] == 0x00);
	BLE_TRUE(services[1].uuid.bytes[15] == 0x0F);
	BLE_TRUE(services[1].startHandle == 6);
	BLE_TRUE(services[1].endHandle == 9);
}


// A span that is too small stores what fits and completes with bufferOverflow. The count is the span.
void TestDiscoverServicesBufferOverflow() {
	ResetStub();
	InstallExitOnWait();
	BleAdapterESP ble;
	StartRadio(ble);

	BleAdapter::RemoteService services[1] = {};
	Completion done;
	BLE_TRUE(ble.DiscoverServices(9, services, [&done](ResultStatus status, uint16 count) {
		done.called = true;
		done.status = status;
		done.count = count;
	}) == ResultStatus::ok);

	ble_gatt_error noError = Status(0);
	ble_gatt_error endOfTable = Status(BLE_HS_EDONE);
	ble_gatt_svc first = {};
	first.start_handle = 1;
	first.end_handle = 2;
	first.uuid.u16.u.type = BLE_UUID_TYPE_16;
	first.uuid.u16.value = 0x1800;
	ble_gatt_svc second = {};
	second.start_handle = 3;
	second.end_handle = 4;
	second.uuid.u16.u.type = BLE_UUID_TYPE_16;
	second.uuid.u16.value = 0x1801;

	bleStubProcedure.discoverServiceCallback(9, &noError, &first, bleStubProcedure.callbackArgument);
	bleStubProcedure.discoverServiceCallback(9, &noError, &second, bleStubProcedure.callbackArgument);
	bleStubProcedure.discoverServiceCallback(9, &endOfTable, nullptr, bleStubProcedure.callbackArgument);

	BLE_TRUE(done.called);
	BLE_TRUE(done.status == ResultStatus::bufferOverflow);
	BLE_TRUE(done.count == 1);
	BLE_TRUE(services[0].uuid == BleAdapter::Uuid(0x1800));
}


// One operation runs per connection. A second one on the same connection is busy, another connection is not, and the slot is free
// again once the first has completed.
void TestSecondOperationOnConnectionIsBusy() {
	ResetStub();
	InstallExitOnWait();
	BleAdapterESP ble;
	StartRadio(ble);

	BleAdapter::RemoteService services[2] = {};
	Completion discovery;
	BLE_TRUE(ble.DiscoverServices(9, services, [&discovery](ResultStatus status, uint16 count) {
		discovery.called = true;
		discovery.status = status;
		discovery.count = count;
	}) == ResultStatus::ok);

	BleAdapter::RemoteCharacteristic characteristic;
	characteristic.valueHandle = 0x21;
	characteristic.properties.read = true;
	uint8 buffer[4] = {};
	BLE_TRUE(ble.ReadCharacteristic(9, characteristic, buffer, [](ResultStatus /*status*/, uint16 /*count*/) { }) == ResultStatus::busy);
	BLE_TRUE(std::strcmp(bleStubProcedure.name, "ble_gattc_disc_all_svcs") == 0);

	ble_gatt_error endOfTable = Status(BLE_HS_EDONE);
	bleStubProcedure.discoverServiceCallback(9, &endOfTable, nullptr, bleStubProcedure.callbackArgument);
	BLE_TRUE(discovery.called);
	BLE_TRUE(discovery.status == ResultStatus::ok);
	BLE_TRUE(discovery.count == 0);

	BLE_TRUE(ble.ReadCharacteristic(9, characteristic, buffer, [](ResultStatus /*status*/, uint16 /*count*/) { }) == ResultStatus::ok);
	BLE_TRUE(ble.ReadCharacteristic(10, characteristic, buffer, [](ResultStatus /*status*/, uint16 /*count*/) { }) == ResultStatus::ok);
}


// Each characteristic ends where the next one's declaration begins, and the last one ends with its service.
void TestDiscoverCharacteristicsSetsEndHandles() {
	ResetStub();
	InstallExitOnWait();
	BleAdapterESP ble;
	StartRadio(ble);

	BleAdapter::RemoteService service;
	service.startHandle = 1;
	service.endHandle = 0x0010;

	BleAdapter::RemoteCharacteristic characteristics[2];
	Completion done;
	BLE_TRUE(ble.DiscoverCharacteristics(9, service, characteristics, [&done](ResultStatus status, uint16 count) {
		done.called = true;
		done.status = status;
		done.count = count;
	}) == ResultStatus::ok);
	BLE_TRUE(std::strcmp(bleStubProcedure.name, "ble_gattc_disc_all_chrs") == 0);
	BLE_TRUE(bleStubProcedure.startHandle == 1);
	BLE_TRUE(bleStubProcedure.endHandle == 0x0010);

	ble_gatt_error noError = Status(0);
	ble_gatt_error endOfTable = Status(BLE_HS_EDONE);
	ble_gatt_chr level = {};
	level.def_handle = 3;
	level.val_handle = 4;
	level.properties = static_cast<uint8_t>(BLE_GATT_CHR_PROP_READ | BLE_GATT_CHR_PROP_NOTIFY);
	level.uuid.u16.u.type = BLE_UUID_TYPE_16;
	level.uuid.u16.value = 0x2A19;
	ble_gatt_chr command = {};
	command.def_handle = 6;
	command.val_handle = 7;
	command.properties = static_cast<uint8_t>(BLE_GATT_CHR_PROP_WRITE | BLE_GATT_CHR_PROP_WRITE_NO_RSP);
	command.uuid.u16.u.type = BLE_UUID_TYPE_16;
	command.uuid.u16.value = 0x2A6E;

	bleStubProcedure.discoverCharacteristicCallback(9, &noError, &level, bleStubProcedure.callbackArgument);
	bleStubProcedure.discoverCharacteristicCallback(9, &noError, &command, bleStubProcedure.callbackArgument);
	bleStubProcedure.discoverCharacteristicCallback(9, &endOfTable, nullptr, bleStubProcedure.callbackArgument);

	BLE_TRUE(done.called);
	BLE_TRUE(done.status == ResultStatus::ok);
	BLE_TRUE(done.count == 2);
	BLE_TRUE(characteristics[0].uuid == BleAdapter::Uuid(0x2A19));
	BLE_TRUE(characteristics[0].declarationHandle == 3);
	BLE_TRUE(characteristics[0].valueHandle == 4);
	BLE_TRUE(characteristics[0].endHandle == 5);
	BLE_TRUE(characteristics[0].properties.read);
	BLE_TRUE(characteristics[0].properties.notify);
	BLE_TRUE(!characteristics[0].properties.write);
	BLE_TRUE(characteristics[1].endHandle == 0x0010);
	BLE_TRUE(characteristics[1].properties.write);
	BLE_TRUE(characteristics[1].properties.writeWithoutResponse);
	BLE_TRUE(!characteristics[1].properties.notify);
}


// The Client Characteristic Configuration is found among the descriptors, and a value at the end of its range has none to discover.
void TestDiscoverDescriptorsFindsConfiguration() {
	ResetStub();
	InstallExitOnWait();
	BleAdapterESP ble;
	StartRadio(ble);

	BleAdapter::RemoteCharacteristic characteristic;
	characteristic.valueHandle = 4;
	characteristic.endHandle = 5;
	BleAdapter::RemoteDescriptor descriptors[2];
	Completion done;
	BLE_TRUE(ble.DiscoverDescriptors(9, characteristic, descriptors, [&done](ResultStatus status, uint16 count) {
		done.called = true;
		done.status = status;
		done.count = count;
	}) == ResultStatus::ok);
	BLE_TRUE(std::strcmp(bleStubProcedure.name, "ble_gattc_disc_all_dscs") == 0);

	// NimBLE takes the handle of the value and begins the search at the next one (ble_gattc.c:2986).
	BLE_TRUE(bleStubProcedure.startHandle == 4);
	BLE_TRUE(bleStubProcedure.endHandle == 5);

	ble_gatt_error noError = Status(0);
	ble_gatt_error endOfTable = Status(BLE_HS_EDONE);
	ble_gatt_dsc configuration = {};
	configuration.handle = 5;
	configuration.uuid.u16.u.type = BLE_UUID_TYPE_16;
	configuration.uuid.u16.value = 0x2902;
	bleStubProcedure.discoverDescriptorCallback(9, &noError, 4, &configuration, bleStubProcedure.callbackArgument);
	bleStubProcedure.discoverDescriptorCallback(9, &endOfTable, 4, nullptr, bleStubProcedure.callbackArgument);

	BLE_TRUE(done.called);
	BLE_TRUE(done.status == ResultStatus::ok);
	BLE_TRUE(done.count == 1);
	BLE_TRUE(characteristic.clientConfigurationHandle == 5);
	BLE_TRUE(descriptors[0].handle == 5);
	BLE_TRUE(descriptors[0].uuid == BleAdapter::Uuid(0x2902));

	BleAdapter::RemoteCharacteristic lastValue;
	lastValue.valueHandle = 5;
	lastValue.endHandle = 5;
	BleAdapter::RemoteDescriptor none[1];
	BLE_TRUE(ble.DiscoverDescriptors(9, lastValue, none, [](ResultStatus /*status*/, uint16 /*count*/) { }) == ResultStatus::notExist);
}


// The parts of a value are put together in the buffer, and the read completes at its end. A value longer than the buffer completes with
// bufferOverflow and a full buffer, and NimBLE is told to ask for no more.
void TestReadCopiesValueAndReportsOverflow() {
	ResetStub();
	InstallExitOnWait();
	BleAdapterESP ble;
	StartRadio(ble);

	BleAdapter::RemoteCharacteristic characteristic;
	characteristic.valueHandle = 0x0021;
	characteristic.properties.read = true;

	uint8 buffer[8] = {};
	Completion done;
	BLE_TRUE(ble.ReadCharacteristic(9, characteristic, buffer, [&done](ResultStatus status, uint16 count) {
		done.called = true;
		done.status = status;
		done.count = count;
	}) == ResultStatus::ok);
	BLE_TRUE(std::strcmp(bleStubProcedure.name, "ble_gattc_read_long") == 0);
	BLE_TRUE(bleStubProcedure.startHandle == 0x0021);

	BLE_TRUE(DeliverPart({ 1, 2, 3 }) == 0);
	BLE_TRUE(!done.called);
	BLE_TRUE(DeliverPart({ 4, 5 }) == 0);
	BLE_TRUE(!done.called);
	DeliverEndOfRead(BLE_HS_EDONE);
	BLE_TRUE(done.called);
	BLE_TRUE(done.status == ResultStatus::ok);
	BLE_TRUE(done.count == 5);
	BLE_TRUE(buffer[0] == 1 && buffer[2] == 3 && buffer[3] == 4 && buffer[4] == 5 && buffer[5] == 0);

	uint8 small[2] = {};
	Completion overflow;
	BLE_TRUE(ble.ReadCharacteristic(9, characteristic, small, [&overflow](ResultStatus status, uint16 count) {
		overflow.called = true;
		overflow.status = status;
		overflow.count = count;
	}) == ResultStatus::ok);
	BLE_TRUE(DeliverPart({ 4, 5, 6 }) != 0);
	BLE_TRUE(overflow.called);
	BLE_TRUE(overflow.status == ResultStatus::bufferOverflow);
	BLE_TRUE(overflow.count == 2);
	BLE_TRUE(small[0] == 4 && small[1] == 5);

	// A characteristic without the read property is refused before the stack is called.
	BleAdapter::RemoteCharacteristic writeOnly;
	writeOnly.valueHandle = 0x0030;
	writeOnly.properties.write = true;
	BLE_TRUE(ble.ReadCharacteristic(9, writeOnly, small, [](ResultStatus /*status*/, uint16 /*count*/) { }) == ResultStatus::notSupported);
}


// A value that fills its last part exactly makes NimBLE ask for one more. A peer that answers with an error in place of an empty part has
// sent the whole value. The same error for the first part is an error.
void TestReadThatEndsWithAnErrorPastTheValue() {
	ResetStub();
	InstallExitOnWait();
	BleAdapterESP ble;
	StartRadio(ble);

	BleAdapter::RemoteCharacteristic characteristic;
	characteristic.valueHandle = 0x0021;
	characteristic.properties.read = true;
	uint8 buffer[8] = {};
	const int errors[2] = { BLE_HS_ATT_ERR(BLE_ATT_ERR_INVALID_OFFSET), BLE_HS_ATT_ERR(BLE_ATT_ERR_ATTR_NOT_LONG) };
	for (int error : errors) {
		Completion done;
		BLE_TRUE(ble.ReadCharacteristic(9, characteristic, buffer, [&done](ResultStatus status, uint16 count) {
			done.called = true;
			done.status = status;
			done.count = count;
		}) == ResultStatus::ok);
		BLE_TRUE(DeliverPart({ 1, 2, 3, 4 }) == 0);
		DeliverEndOfRead(error);
		BLE_TRUE(done.called && done.status == ResultStatus::ok && done.count == 4);
	}

	Completion refused;
	BLE_TRUE(ble.ReadCharacteristic(9, characteristic, buffer, [&refused](ResultStatus status, uint16 count) {
		refused.called = true;
		refused.status = status;
		refused.count = count;
	}) == ResultStatus::ok);
	DeliverEndOfRead(BLE_HS_ATT_ERR(BLE_ATT_ERR_INVALID_OFFSET));
	BLE_TRUE(refused.called && refused.status != ResultStatus::ok && refused.count == 0);
}


// A write with a response completes with the peer's answer. A write without one returns when it is queued and takes no slot.
void TestWriteAndWriteWithoutResponse() {
	ResetStub();
	InstallExitOnWait();
	BleAdapterESP ble;
	StartRadio(ble);

	BleAdapter::RemoteCharacteristic characteristic;
	characteristic.valueHandle = 0x0030;
	characteristic.properties.write = true;
	characteristic.properties.writeWithoutResponse = true;

	const uint8 data[2] = { 0xAA, 0xBB };
	Completion done;
	BLE_TRUE(ble.WriteCharacteristic(9, characteristic, data, [&done](ResultStatus status) {
		done.called = true;
		done.status = status;
	}) == ResultStatus::ok);
	BLE_TRUE(std::strcmp(bleStubProcedure.name, "ble_gattc_write_flat") == 0);
	BLE_TRUE(bleStubProcedure.startHandle == 0x0030);
	BLE_TRUE(bleStubProcedure.value == std::vector<uint8_t>({ 0xAA, 0xBB }));

	ble_gatt_error noError = Status(0);
	bleStubProcedure.attributeCallback(9, &noError, nullptr, bleStubProcedure.callbackArgument);
	BLE_TRUE(done.called);
	BLE_TRUE(done.status == ResultStatus::ok);

	BLE_TRUE(ble.WriteCharacteristicWithoutResponse(9, characteristic, data) == ResultStatus::ok);
	BLE_TRUE(std::strcmp(bleStubProcedure.name, "ble_gattc_write_no_rsp_flat") == 0);
	BLE_TRUE(bleStubProcedure.value == std::vector<uint8_t>({ 0xAA, 0xBB }));

	// No slot was taken, so a discovery on the same connection starts.
	BleAdapter::RemoteService services[1] = {};
	BLE_TRUE(ble.DiscoverServices(9, services, [](ResultStatus /*status*/, uint16 /*count*/) { }) == ResultStatus::ok);

	BleAdapter::RemoteCharacteristic readOnly;
	readOnly.valueHandle = 0x0031;
	readOnly.properties.read = true;
	BLE_TRUE(ble.WriteCharacteristicWithoutResponse(9, readOnly, data) == ResultStatus::notSupported);
}


// A subscription writes the configuration, and a notification reaches the characteristic of its value handle on its connection only.
void TestSubscribeDeliversNotificationsToItsCharacteristic() {
	ResetStub();
	InstallExitOnWait();
	BleAdapterESP ble;
	StartRadio(ble);
	BLE_TRUE(ble.Connect(PeerAddress(), BleAdapter::ConnectConfig()) == ResultStatus::ok);

	BleAdapter::RemoteCharacteristic chr;
	chr.valueHandle = 0x0021;
	chr.clientConfigurationHandle = 0x0022;
	chr.properties.notify = true;

	BleAdapter::RemoteCharacteristic other;
	other.valueHandle = 0x0031;
	other.clientConfigurationHandle = 0x0032;
	other.properties.notify = true;
	other.properties.indicate = true;

	Received received;
	int otherCount = 0;
	chr.onNotify = [&received](BleAdapter::ConnectionHandle connection, std::span<const uint8> value, bool indication) {
		received.count++;
		received.connection = connection;
		received.indication = indication;
		received.value.assign(value.begin(), value.end());
	};
	other.onNotify = [&otherCount](BleAdapter::ConnectionHandle /*connection*/, std::span<const uint8> /*value*/, bool /*indication*/) {
		otherCount++;
	};

	ble_gatt_error noError = Status(0);
	Completion first;
	BLE_TRUE(ble.Subscribe(9, chr, false, [&first](ResultStatus status) {
		first.called = true;
		first.status = status;
	}) == ResultStatus::ok);
	BLE_TRUE(std::strcmp(bleStubProcedure.name, "ble_gattc_write_flat") == 0);
	BLE_TRUE(bleStubProcedure.startHandle == 0x0022);
	BLE_TRUE(bleStubProcedure.value == std::vector<uint8_t>({ 0x01, 0x00 }));
	bleStubProcedure.attributeCallback(9, &noError, nullptr, bleStubProcedure.callbackArgument);
	BLE_TRUE(first.called && first.status == ResultStatus::ok);

	Completion second;
	BLE_TRUE(ble.Subscribe(9, other, true, [&second](ResultStatus status) {
		second.called = true;
		second.status = status;
	}) == ResultStatus::ok);
	BLE_TRUE(bleStubProcedure.startHandle == 0x0032);
	BLE_TRUE(bleStubProcedure.value == std::vector<uint8_t>({ 0x02, 0x00 }));
	bleStubProcedure.attributeCallback(9, &noError, nullptr, bleStubProcedure.callbackArgument);
	BLE_TRUE(second.called && second.status == ResultStatus::ok);

	DeliverNotification(9, 0x0021, { 7, 8 }, false);
	BLE_TRUE(received.count == 1);
	BLE_TRUE(otherCount == 0);
	BLE_TRUE(received.connection == 9);
	BLE_TRUE(!received.indication);
	BLE_TRUE(received.value == std::vector<uint8>({ 7, 8 }));

	DeliverNotification(9, 0x0031, { 5 }, true);
	BLE_TRUE(received.count == 1);
	BLE_TRUE(otherCount == 1);

	DeliverNotification(8, 0x0021, { 9 }, false);
	BLE_TRUE(received.count == 1);
}


// A subscription that the peer refuses is dropped, so its notifications are not delivered. An unsubscription drops the subscription
// when it completes. A characteristic without a configuration handle cannot be unsubscribed.
void TestFailedSubscribeAndUnsubscribeDropNotifications() {
	ResetStub();
	InstallExitOnWait();
	BleAdapterESP ble;
	StartRadio(ble);
	BLE_TRUE(ble.Connect(PeerAddress(), BleAdapter::ConnectConfig()) == ResultStatus::ok);

	BleAdapter::RemoteCharacteristic chr;
	chr.valueHandle = 0x0021;
	chr.clientConfigurationHandle = 0x0022;
	chr.properties.notify = true;

	int chrCount = 0;
	chr.onNotify = [&chrCount](BleAdapter::ConnectionHandle /*connection*/, std::span<const uint8> /*value*/, bool /*indication*/) {
		chrCount++;
	};

	Completion refused;
	BLE_TRUE(ble.Subscribe(9, chr, false, [&refused](ResultStatus status) {
		refused.called = true;
		refused.status = status;
	}) == ResultStatus::ok);
	ble_gatt_error attributeNotFound = Status(BLE_HS_ATT_ERR(BLE_ATT_ERR_ATTR_NOT_FOUND));
	bleStubProcedure.attributeCallback(9, &attributeNotFound, nullptr, bleStubProcedure.callbackArgument);
	BLE_TRUE(refused.called);
	BLE_TRUE(refused.status == ResultStatus::notExist);

	DeliverNotification(9, 0x0021, { 1 }, false);
	BLE_TRUE(chrCount == 0);

	ble_gatt_error noError = Status(0);
	Completion subscribed;
	BLE_TRUE(ble.Subscribe(9, chr, false, [&subscribed](ResultStatus status) {
		subscribed.called = true;
		subscribed.status = status;
	}) == ResultStatus::ok);
	bleStubProcedure.attributeCallback(9, &noError, nullptr, bleStubProcedure.callbackArgument);
	DeliverNotification(9, 0x0021, { 2 }, false);
	BLE_TRUE(chrCount == 1);

	Completion unsubscribed;
	BLE_TRUE(ble.Unsubscribe(9, chr, [&unsubscribed](ResultStatus status) {
		unsubscribed.called = true;
		unsubscribed.status = status;
	}) == ResultStatus::ok);
	BLE_TRUE(bleStubProcedure.value == std::vector<uint8_t>({ 0x00, 0x00 }));
	bleStubProcedure.attributeCallback(9, &noError, nullptr, bleStubProcedure.callbackArgument);
	BLE_TRUE(unsubscribed.called && unsubscribed.status == ResultStatus::ok);
	DeliverNotification(9, 0x0021, { 3 }, false);
	BLE_TRUE(chrCount == 1);

	BleAdapter::RemoteCharacteristic unknown;
	unknown.valueHandle = 0x0040;
	BLE_TRUE(ble.Unsubscribe(9, unknown, [](ResultStatus /*status*/) { }) == ResultStatus::notExist);
}


}


int main() {
	TestConnectStartsAttemptAndReportsConnected();
	TestConnectFailureTimeoutAndCancelEvents();
	TestConnectionThatEndsBeforeItWasReported();
	TestConnectRefusesBadTimeoutAndSecondAttempt();
	TestListenersAndOnEventReceiveEachEvent();
	TestListenerRemovedDuringDispatchIsSkipped();
	TestDiscoverServicesCompletesWithEntries();
	TestDiscoverServicesBufferOverflow();
	TestSecondOperationOnConnectionIsBusy();
	TestDiscoverCharacteristicsSetsEndHandles();
	TestDiscoverDescriptorsFindsConfiguration();
	TestReadCopiesValueAndReportsOverflow();
	TestReadThatEndsWithAnErrorPastTheValue();
	TestWriteAndWriteWithoutResponse();
	TestSubscribeDeliversNotificationsToItsCharacteristic();
	TestFailedSubscribeAndUnsubscribeDropNotifications();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestBLECentral: %d check(s) failed\n", failureCount);
		return 1;
	}

	return 0;
}
