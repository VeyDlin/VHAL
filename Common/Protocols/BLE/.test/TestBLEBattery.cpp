#include <VHAL.h>
#include <VhalCheck.h>
#include "FakeBLEAdapter.h"
#include <Protocols/BLE/BatteryService.h>

#include <array>
#include <cstddef>


// Host tests of the Battery Service: the level is one byte, read and notify, clamped to 0 to 100, and notified only when it changed.


namespace {


// The level is a single byte, so a notification carries one byte of the value.
void TestServiceAndLevelCharacteristicInTable() {
	FakeBLEAdapter ble;
	BatteryService battery(ble);

	VHAL_CHECK(battery.Register() == ResultStatus::ok);
	VHAL_CHECK(ble.FindService(BLEAdapter::Uuid(0x180F)) != nullptr);

	BLEAdapter::Characteristic *level = ble.FindCharacteristic(BLEAdapter::Uuid(0x2A19));
	VHAL_CHECK(level != nullptr);
	if (level != nullptr) {
		VHAL_CHECK(level->properties.read);
		VHAL_CHECK(level->properties.notify);
		VHAL_CHECK(!level->properties.write);
		VHAL_CHECK(!level->properties.writeWithoutResponse);
		VHAL_CHECK(level->GetLength() == 1);
	}
}


// Before any SetLevel() the level is zero, and a read of it is one zero byte.
void TestInitialLevelIsZero() {
	FakeBLEAdapter ble;
	BatteryService battery(ble);

	VHAL_CHECK(battery.Register() == ResultStatus::ok);
	VHAL_CHECK(battery.GetLevel() == 0);
	const std::array<uint8, 1> expected = { 0x00 };
	BLEAdapter::Characteristic *level = ble.FindCharacteristic(BLEAdapter::Uuid(0x2A19));
	VHAL_CHECK(level != nullptr);
	if (level != nullptr) {
		VHAL_CHECK(SameBytes(ValueOf(*level), expected));
	}
}


// Before the radio starts there are no peers: the level is stored and nothing is notified.
void TestLevelBeforeStartIsStoredNotNotified() {
	FakeBLEAdapter ble;
	BatteryService battery(ble);
	battery.Register();

	VHAL_CHECK(battery.SetLevel(50) == ResultStatus::ok);
	VHAL_CHECK(battery.GetLevel() == 50);
	VHAL_CHECK(ble.notifyCalls == 0);
}


// A level that changed is notified with its one byte; the same level again is not notified.
void TestChangedLevelIsNotifiedOnce() {
	FakeBLEAdapter ble;
	BatteryService battery(ble);
	battery.Register();
	ble.SetStarted(true);

	VHAL_CHECK(battery.SetLevel(50) == ResultStatus::ok);
	VHAL_CHECK(ble.notifyCalls == 1);
	VHAL_CHECK(battery.SetLevel(50) == ResultStatus::ok);
	VHAL_CHECK(ble.notifyCalls == 1);

	VHAL_CHECK(battery.SetLevel(49) == ResultStatus::ok);
	VHAL_CHECK(ble.notifyCalls == 2);
	VHAL_CHECK(ble.notifications.size() == 2);
	if (ble.notifications.size() == 2) {
		const std::array<uint8, 1> expected = { 0x31 };
		VHAL_CHECK(SameBytes(ble.notifications[1].value, expected));
	}
}


// Levels above 100 clamp to 100, and levels below 0 clamp to 0. Clamped to the same level is no change.
void TestLevelClampsToZeroAndHundred() {
	FakeBLEAdapter ble;
	BatteryService battery(ble);
	battery.Register();
	ble.SetStarted(true);

	VHAL_CHECK(battery.SetLevel(150) == ResultStatus::ok);
	VHAL_CHECK(battery.GetLevel() == 100);
	VHAL_CHECK(ble.notifications.size() == 1);
	if (ble.notifications.size() == 1) {
		const std::array<uint8, 1> expected = { 0x64 };
		VHAL_CHECK(SameBytes(ble.notifications[0].value, expected));
	}

	VHAL_CHECK(battery.SetLevel(1000) == ResultStatus::ok);
	VHAL_CHECK(ble.notifyCalls == 1);

	VHAL_CHECK(battery.SetLevel(-5) == ResultStatus::ok);
	VHAL_CHECK(battery.GetLevel() == 0);
	VHAL_CHECK(ble.notifyCalls == 2);
	if (ble.notifications.size() == 2) {
		const std::array<uint8, 1> expected = { 0x00 };
		VHAL_CHECK(SameBytes(ble.notifications[1].value, expected));
	}
}


// A notification that the stack refuses is returned, and the level is still stored.
void TestRefusedNotificationReturnsStatusAndKeepsLevel() {
	FakeBLEAdapter ble;
	BatteryService battery(ble);
	battery.Register();
	ble.SetStarted(true);
	ble.failNotifyCall = 1;

	VHAL_CHECK(battery.SetLevel(10) == ResultStatus::busy);
	VHAL_CHECK(battery.GetLevel() == 10);
	VHAL_CHECK(ble.notifications.empty());
}


}


int main() {
	TestServiceAndLevelCharacteristicInTable();
	TestInitialLevelIsZero();
	TestLevelBeforeStartIsStoredNotNotified();
	TestChangedLevelIsNotifiedOnce();
	TestLevelClampsToZeroAndHundred();
	TestRefusedNotificationReturnsStatusAndKeepsLevel();

	return VhalCheck::Finish("TestBLEBattery");
}
