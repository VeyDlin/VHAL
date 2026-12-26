#include <VHAL.h>
#include <VhalCheck.h>
#include "FakeBleAdapter.h"

#include <vector>


// Host tests of the listener list of BleAdapter, on the fake adapter: onEvent runs first and each listener after it, in the order they
// were added. A listener removed or added while an event runs keeps the list consistent, and a removal waits for the event to end.
// The callbacks capture one pointer to a context struct: a Callback::Function holds 16 bytes of callable.


namespace {


// The three nodes of a test and what their callbacks count.
struct Scene {
	FakeBleAdapter ble;
	BleAdapter::EventListener first;
	BleAdapter::EventListener second;
	BleAdapter::EventListener third;
	int firstCount = 0;
	int secondCount = 0;
	int thirdCount = 0;
	bool flag = false;
	bool linkedDuringEvent = false;
	std::vector<int> order;
};


// onEvent runs first, then the listeners in the order they were added. The order is recorded as 0 for onEvent and 1, 2 for the listeners.
void TestOnEventThenListenersInAddOrder() {
	Scene scene;

	scene.ble.onEvent = [&scene](BleAdapter::Event event, BleAdapter::ConnectionHandle connection) {
		VHAL_CHECK(event == BleAdapter::Event::Connected);
		VHAL_CHECK(connection == 7);
		scene.order.push_back(0);
	};

	scene.first.onEvent = [&scene](BleAdapter::Event /*event*/, BleAdapter::ConnectionHandle /*connection*/) {
		scene.order.push_back(1);
	};
	scene.second.onEvent = [&scene](BleAdapter::Event /*event*/, BleAdapter::ConnectionHandle /*connection*/) {
		scene.order.push_back(2);
	};

	VHAL_CHECK(scene.ble.AddEventListener(scene.first) == ResultStatus::ok);
	VHAL_CHECK(scene.ble.AddEventListener(scene.second) == ResultStatus::ok);
	scene.ble.Raise(BleAdapter::Event::Connected, 7);
	VHAL_CHECK(scene.order == (std::vector<int>{ 0, 1, 2 }));

	VHAL_CHECK(scene.ble.RemoveEventListener(scene.first) == ResultStatus::ok);
	VHAL_CHECK(scene.ble.RemoveEventListener(scene.second) == ResultStatus::ok);
}


// Adding a listener twice links it once, and a listener that was removed is not called again.
void TestAddTwiceLinksOnceAndRemovedListenerStops() {
	Scene scene;
	scene.first.onEvent = [&scene](BleAdapter::Event /*event*/, BleAdapter::ConnectionHandle /*connection*/) {
		scene.firstCount++;
	};

	VHAL_CHECK(scene.ble.AddEventListener(scene.first) == ResultStatus::ok);
	VHAL_CHECK(scene.ble.AddEventListener(scene.first) == ResultStatus::ok);
	scene.ble.Raise(BleAdapter::Event::Disconnected, 1);
	VHAL_CHECK(scene.firstCount == 1);

	VHAL_CHECK(scene.ble.RemoveEventListener(scene.first) == ResultStatus::ok);
	VHAL_CHECK(!scene.first.IsLinked());
	scene.ble.Raise(BleAdapter::Event::Disconnected, 1);
	VHAL_CHECK(scene.firstCount == 1);
	VHAL_CHECK(scene.ble.RemoveEventListener(scene.first) == ResultStatus::notExist);
}


// A listener that removes another during an event stops it for that event. The removed node is still linked until the event ends.
void TestRemovalDuringDispatchSkipsAndUnlinksAfterEvent() {
	Scene scene;

	scene.first.onEvent = [&scene](BleAdapter::Event /*event*/, BleAdapter::ConnectionHandle /*connection*/) {
		scene.firstCount++;
		if (scene.firstCount == 1) {
			VHAL_CHECK(scene.ble.RemoveEventListener(scene.second) == ResultStatus::ok);
			scene.linkedDuringEvent = scene.second.IsLinked();
		}
	};
	scene.second.onEvent = [&scene](BleAdapter::Event /*event*/, BleAdapter::ConnectionHandle /*connection*/) {
		scene.secondCount++;
	};

	VHAL_CHECK(scene.ble.AddEventListener(scene.first) == ResultStatus::ok);
	VHAL_CHECK(scene.ble.AddEventListener(scene.second) == ResultStatus::ok);
	scene.ble.Raise(BleAdapter::Event::Connected, 1);
	VHAL_CHECK(scene.firstCount == 1);
	VHAL_CHECK(scene.secondCount == 0);
	VHAL_CHECK(scene.linkedDuringEvent);
	VHAL_CHECK(!scene.second.IsLinked());

	scene.ble.Raise(BleAdapter::Event::Connected, 2);
	VHAL_CHECK(scene.firstCount == 2);
	VHAL_CHECK(scene.secondCount == 0);

	VHAL_CHECK(scene.ble.RemoveEventListener(scene.first) == ResultStatus::ok);
}


// A listener removes itself from its callback and is called once. The listener after it is still called.
void TestSelfRemovalDuringDispatchKeepsTheRest() {
	Scene scene;

	scene.first.onEvent = [&scene](BleAdapter::Event /*event*/, BleAdapter::ConnectionHandle /*connection*/) {
		scene.firstCount++;
		VHAL_CHECK(scene.ble.RemoveEventListener(scene.first) == ResultStatus::ok);
	};
	scene.second.onEvent = [&scene](BleAdapter::Event /*event*/, BleAdapter::ConnectionHandle /*connection*/) {
		scene.secondCount++;
	};

	VHAL_CHECK(scene.ble.AddEventListener(scene.first) == ResultStatus::ok);
	VHAL_CHECK(scene.ble.AddEventListener(scene.second) == ResultStatus::ok);
	scene.ble.Raise(BleAdapter::Event::MtuChanged, 3);
	VHAL_CHECK(scene.firstCount == 1);
	VHAL_CHECK(scene.secondCount == 1);
	VHAL_CHECK(!scene.first.IsLinked());

	scene.ble.Raise(BleAdapter::Event::MtuChanged, 3);
	VHAL_CHECK(scene.firstCount == 1);
	VHAL_CHECK(scene.secondCount == 2);

	VHAL_CHECK(scene.ble.RemoveEventListener(scene.second) == ResultStatus::ok);
}


// A listener added during an event joins the end of the list. The event that is running has already reached the end, so the first
// event does not reach the new listener, and every later event does.
void TestAddDuringDispatchJoinsTheList() {
	Scene scene;

	scene.first.onEvent = [&scene](BleAdapter::Event /*event*/, BleAdapter::ConnectionHandle /*connection*/) {
		if (!scene.flag) {
			scene.flag = true;
			VHAL_CHECK(scene.ble.AddEventListener(scene.second) == ResultStatus::ok);
		}
	};
	scene.second.onEvent = [&scene](BleAdapter::Event /*event*/, BleAdapter::ConnectionHandle /*connection*/) {
		scene.secondCount++;
	};

	VHAL_CHECK(scene.ble.AddEventListener(scene.first) == ResultStatus::ok);
	scene.ble.Raise(BleAdapter::Event::ScanStopped, BleAdapter::invalidConnection);
	VHAL_CHECK(scene.secondCount == 0);
	VHAL_CHECK(scene.second.IsLinked());
	scene.ble.Raise(BleAdapter::Event::ScanStopped, BleAdapter::invalidConnection);
	VHAL_CHECK(scene.secondCount == 1);

	VHAL_CHECK(scene.ble.RemoveEventListener(scene.first) == ResultStatus::ok);
	VHAL_CHECK(scene.ble.RemoveEventListener(scene.second) == ResultStatus::ok);
}


// Removing a listener and adding it back during the same event cancels the removal, so the listener is called for that event.
void TestReAddDuringDispatchCancelsPendingRemoval() {
	Scene scene;

	scene.first.onEvent = [&scene](BleAdapter::Event /*event*/, BleAdapter::ConnectionHandle /*connection*/) {
		if (!scene.flag) {
			scene.flag = true;
			VHAL_CHECK(scene.ble.RemoveEventListener(scene.second) == ResultStatus::ok);
			VHAL_CHECK(scene.ble.AddEventListener(scene.second) == ResultStatus::ok);
		}
	};
	scene.second.onEvent = [&scene](BleAdapter::Event /*event*/, BleAdapter::ConnectionHandle /*connection*/) {
		scene.secondCount++;
	};

	VHAL_CHECK(scene.ble.AddEventListener(scene.first) == ResultStatus::ok);
	VHAL_CHECK(scene.ble.AddEventListener(scene.second) == ResultStatus::ok);
	scene.ble.Raise(BleAdapter::Event::AdvertisingStopped, BleAdapter::invalidConnection);
	VHAL_CHECK(scene.secondCount == 1);
	VHAL_CHECK(scene.second.IsLinked());

	VHAL_CHECK(scene.ble.RemoveEventListener(scene.first) == ResultStatus::ok);
	VHAL_CHECK(scene.ble.RemoveEventListener(scene.second) == ResultStatus::ok);
}


// A port without the central role and the GATT client gets notSupported from the base class. The fake has both roles, so the base class is named.
void TestCentralAndClientDefaultToNotSupported() {
	FakeBleAdapter ble;
	BleAdapter::RemoteService services[1];
	BleAdapter::RemoteCharacteristic characteristic;
	const uint8 value[1] = { 0 };

	VHAL_CHECK(ble.BleAdapter::Connect(BleAdapter::Address{}, BleAdapter::ConnectConfig()) == ResultStatus::notSupported);
	VHAL_CHECK(ble.BleAdapter::CancelConnect() == ResultStatus::notSupported);
	VHAL_CHECK(ble.BleAdapter::DiscoverServices(1, services, [](ResultStatus /*status*/, uint16 /*count*/) { }) == ResultStatus::notSupported);
	VHAL_CHECK(ble.BleAdapter::ReadCharacteristic(1, characteristic, std::span<uint8>(), [](ResultStatus /*status*/, uint16 /*count*/) { }) == ResultStatus::notSupported);
	VHAL_CHECK(ble.BleAdapter::WriteCharacteristicWithoutResponse(1, characteristic, value) == ResultStatus::notSupported);
	VHAL_CHECK(ble.BleAdapter::Subscribe(1, characteristic, false, [](ResultStatus /*status*/) { }) == ResultStatus::notSupported);
}


// The fake without a peer is a port without the central role.
void TestFakeWithoutPeerHasNoCentralRole() {
	FakeBleAdapter ble;
	VHAL_CHECK(ble.Connect(BleAdapter::Address{}, BleAdapter::ConnectConfig()) == ResultStatus::notSupported);
	VHAL_CHECK(ble.CancelConnect() == ResultStatus::notSupported);
}


}


int main() {
	TestOnEventThenListenersInAddOrder();
	TestAddTwiceLinksOnceAndRemovedListenerStops();
	TestRemovalDuringDispatchSkipsAndUnlinksAfterEvent();
	TestSelfRemovalDuringDispatchKeepsTheRest();
	TestAddDuringDispatchJoinsTheList();
	TestReAddDuringDispatchCancelsPendingRemoval();
	TestCentralAndClientDefaultToNotSupported();
	TestFakeWithoutPeerHasNoCentralRole();

	return VhalCheck::Finish("TestBLEEventListeners");
}
