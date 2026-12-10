#include <VHAL.h>
#include <VhalCheck.h>
#include "FakeBLEAdapter.h"
#include "HidTestHelpers.h"
#include <Protocols/BLE/HID/BleConsumerControl.h>
#include <Protocols/BLE/HID/BleKeyboard.h>
#include <Protocols/BLE/HID/BleMouse.h>
#include <Protocols/BLE/HID/HidService.h>
#include <array>
#include <cstddef>
#include <vector>


// Citations of the old nRF8001 driver (`nRF8001.h`, `BLE*.h`, `utility/...`) refer to it as it was at commit d693b65, before it was removed.
//
// Host tests of the report bytes of the BLE HID devices. The expected bytes are written out here from the references: the letter key codes
// are the KEYCODE_* defines of the nRF8001 driver's BLEKeyboard.h, the modifiers are the usages 0xE0 to 0xE7 of its descriptor, and the mouse
// and consumer layouts are the USB boot descriptors they follow. The code under test computes none of them.


namespace {


using KeyboardService = HidService<true, false, false>;
using MouseService = HidService<false, true, false>;
using ConsumerService = HidService<false, false, true>;
using AllService = HidService<true, true, true>;


// The keyboard, the whole keyboard report of eight bytes: modifiers, reserved, six keys.
const std::array<uint8, 8> keyboardEmpty = { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 };


// A key press reports the key in the first key slot, and the release reports nothing.
void TestKeyPressAndReleaseReports() {
	FakeBLEAdapter ble;
	ble.SetStarted(true);
	KeyboardService hid;
	hid.Register(ble);
	BleKeyboard keyboard(ble, hid.KeyboardInput(), hid.KeyboardOutput());
	hid.KeyboardInput().GetCharacteristic().onSubscribe(0, true, false);

	// KEYCODE_A 0x04 (BLEKeyboard.h).
	VHAL_CHECK(keyboard.Press(0x04) == ResultStatus::ok);
	VHAL_CHECK(ble.notifications.size() == 1);
	if (ble.notifications.size() == 1) {
		const std::array<uint8, 8> expected = { 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00 };
		VHAL_CHECK(SameBytes(ble.notifications[0].value, expected));
	}

	VHAL_CHECK(keyboard.Release(0x04) == ResultStatus::ok);
	VHAL_CHECK(ble.notifications.size() == 2);
	if (ble.notifications.size() == 2) {
		VHAL_CHECK(SameBytes(ble.notifications[1].value, keyboardEmpty));
	}

	// Pressing a key that is held sends nothing; releasing a key that is not held sends nothing.
	VHAL_CHECK(keyboard.Release(0x04) == ResultStatus::ok);
	VHAL_CHECK(ble.notifications.size() == 2);
}


// A modifier is a bit of the first byte: Left Control is usage 0xE0 and bit 0 (BLEKeyboard.h, modifiers 0xE0 to 0xE7). Left Shift is 0xE1
// and bit 1, the bit BleKeyboard::leftShift names.
void TestModifierIsAByteBit() {
	FakeBLEAdapter ble;
	ble.SetStarted(true);
	KeyboardService hid;
	hid.Register(ble);
	BleKeyboard keyboard(ble, hid.KeyboardInput(), hid.KeyboardOutput());
	hid.KeyboardInput().GetCharacteristic().onSubscribe(0, true, false);

	VHAL_CHECK(keyboard.Press(0xE0) == ResultStatus::ok);
	VHAL_CHECK(keyboard.Press(0xE1) == ResultStatus::ok);
	VHAL_CHECK(ble.notifications.size() == 2);
	if (ble.notifications.size() == 2) {
		const std::array<uint8, 8> control = { 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 };
		const std::array<uint8, 8> controlShift = { 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 };
		VHAL_CHECK(SameBytes(ble.notifications[0].value, control));
		VHAL_CHECK(SameBytes(ble.notifications[1].value, controlShift));
	}

	VHAL_CHECK(keyboard.Modifiers() == 0x03);
}


// TypeText("Hi") types H with Shift (the upper case of KEYCODE_H 0x0B) and then i (KEYCODE_I 0x0C). Each character is a press and a release.
void TestTypedTextIsPressAndReleasePerCharacter() {
	FakeBLEAdapter ble;
	ble.SetStarted(true);
	KeyboardService hid;
	hid.Register(ble);
	BleKeyboard keyboard(ble, hid.KeyboardInput(), hid.KeyboardOutput());
	hid.KeyboardInput().GetCharacteristic().onSubscribe(0, true, false);

	VHAL_CHECK(keyboard.TypeText("Hi") == 2);
	VHAL_CHECK(ble.notifications.size() == 4);
	if (ble.notifications.size() == 4) {
		const std::array<uint8, 8> shiftH = { 0x02, 0x00, 0x0B, 0x00, 0x00, 0x00, 0x00, 0x00 };
		const std::array<uint8, 8> keyI = { 0x00, 0x00, 0x0C, 0x00, 0x00, 0x00, 0x00, 0x00 };
		VHAL_CHECK(SameBytes(ble.notifications[0].value, shiftH));
		VHAL_CHECK(SameBytes(ble.notifications[1].value, keyboardEmpty));
		VHAL_CHECK(SameBytes(ble.notifications[2].value, keyI));
		VHAL_CHECK(SameBytes(ble.notifications[3].value, keyboardEmpty));
	}

	// A character with no key stops the text, and the report of the stop is not sent.
	VHAL_CHECK(keyboard.TypeText("\x80") == 0);
	VHAL_CHECK(ble.notifications.size() == 4);
}


// Six keys fill the report; a seventh held key makes every key slot ErrorRollOver (0x01) until a key is released.
void TestSeventhKeyIsErrorRollOver() {
	FakeBLEAdapter ble;
	ble.SetStarted(true);
	KeyboardService hid;
	hid.Register(ble);
	BleKeyboard keyboard(ble, hid.KeyboardInput(), hid.KeyboardOutput());
	hid.KeyboardInput().GetCharacteristic().onSubscribe(0, true, false);

	// KEYCODE_A to KEYCODE_G: 0x04 to 0x0A.
	for (uint8 key = 0x04; key <= 0x0A; key++) {
		VHAL_CHECK(keyboard.Press(key) == ResultStatus::ok);
	}

	VHAL_CHECK(ble.notifications.size() == 7);
	if (ble.notifications.size() == 7) {
		const std::array<uint8, 8> rollOver = { 0x00, 0x00, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01 };
		VHAL_CHECK(SameBytes(ble.notifications[6].value, rollOver));
	}
}


// The host's LED output report is one byte: the five LED bits, the top three ignored. It comes to onLeds once per change.
void TestLedOutputWriteCallsOnLeds() {
	FakeBLEAdapter ble;
	ble.SetStarted(true);
	KeyboardService hid;
	hid.Register(ble);
	BleKeyboard keyboard(ble, hid.KeyboardInput(), hid.KeyboardOutput());

	uint8 reported = 0;
	std::size_t calls = 0;
	keyboard.onLeds = [&reported, &calls](uint8 leds) {
		reported = leds;
		calls++;
	};

	BLEAdapter::Characteristic& output = hid.KeyboardOutput().GetCharacteristic();
	const std::array<uint8, 1> capsLock = { 0x02 };
	VHAL_CHECK(ble.RemoteWrite(output, capsLock, 0) == ResultStatus::ok);
	VHAL_CHECK(calls == 1);
	VHAL_CHECK(reported == 0x02);
	VHAL_CHECK(keyboard.Leds() == 0x02);

	// The same LEDs again are not reported. Bits above the five LEDs are masked off: 0xFF is 0x1F.
	VHAL_CHECK(ble.RemoteWrite(output, capsLock, 0) == ResultStatus::ok);
	VHAL_CHECK(calls == 1);
	const std::array<uint8, 1> allBits = { 0xFF };
	VHAL_CHECK(ble.RemoteWrite(output, allBits, 0) == ResultStatus::ok);
	VHAL_CHECK(calls == 2);
	VHAL_CHECK(reported == 0x1F);
}


// Before a subscription the keys still change, and nothing is sent. The first report after the subscription carries the keys held.
void TestNoReportBeforeSubscriptionKeepsTheKeys() {
	FakeBLEAdapter ble;
	ble.SetStarted(true);
	KeyboardService hid;
	hid.Register(ble);
	BleKeyboard keyboard(ble, hid.KeyboardInput(), hid.KeyboardOutput());

	VHAL_CHECK(keyboard.Press(0x04) == ResultStatus::ok);
	VHAL_CHECK(ble.notifyCalls == 0);

	hid.KeyboardInput().GetCharacteristic().onSubscribe(0, true, false);
	VHAL_CHECK(keyboard.Press(0x05) == ResultStatus::ok);
	VHAL_CHECK(ble.notifications.size() == 1);
	if (ble.notifications.size() == 1) {
		const std::array<uint8, 8> both = { 0x00, 0x00, 0x04, 0x05, 0x00, 0x00, 0x00, 0x00 };
		VHAL_CHECK(SameBytes(ble.notifications[0].value, both));
	}
}


// A refused notification is busy, and the state is the one before the press. The retry sends the same press.
void TestRefusedReportRestoresTheState() {
	FakeBLEAdapter ble;
	ble.SetStarted(true);
	KeyboardService hid;
	hid.Register(ble);
	BleKeyboard keyboard(ble, hid.KeyboardInput(), hid.KeyboardOutput());
	hid.KeyboardInput().GetCharacteristic().onSubscribe(0, true, false);

	ble.failNotifyCall = 1;
	VHAL_CHECK(keyboard.Press(0x04) == ResultStatus::busy);
	VHAL_CHECK(!keyboard.IsHeld(0x04));
	VHAL_CHECK(ble.notifications.empty());

	VHAL_CHECK(keyboard.Press(0x04) == ResultStatus::ok);
	VHAL_CHECK(ble.notifications.size() == 1);
	if (ble.notifications.size() == 1) {
		const std::array<uint8, 8> expected = { 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00 };
		VHAL_CHECK(SameBytes(ble.notifications[0].value, expected));
	}
}


// A tap is two reports. When the release is refused the key stays held, and Release() sends it again.
void TestRefusedReleaseKeepsTheKeyHeld() {
	FakeBLEAdapter ble;
	ble.SetStarted(true);
	KeyboardService hid;
	hid.Register(ble);
	BleKeyboard keyboard(ble, hid.KeyboardInput(), hid.KeyboardOutput());
	hid.KeyboardInput().GetCharacteristic().onSubscribe(0, true, false);

	// The second notification is refused: the press went out, the release did not.
	ble.failNotifyCall = 2;
	VHAL_CHECK(keyboard.Tap(0x04, 0) == ResultStatus::busy);
	VHAL_CHECK(ble.notifications.size() == 1);
	VHAL_CHECK(keyboard.IsHeld(0x04));

	VHAL_CHECK(keyboard.Release(0x04) == ResultStatus::ok);
	VHAL_CHECK(ble.notifications.size() == 2);
	if (ble.notifications.size() == 2) {
		VHAL_CHECK(SameBytes(ble.notifications[1].value, keyboardEmpty));
	}
}


// A mouse move of 5 right and 3 up: the report is the buttons, X, Y and the wheel, with Y as the byte of -3.
void TestMouseMoveReport() {
	FakeBLEAdapter ble;
	ble.SetStarted(true);
	MouseService hid;
	hid.Register(ble);
	BleMouse mouse(ble, hid.MouseInput());
	hid.MouseInput().GetCharacteristic().onSubscribe(0, true, false);

	VHAL_CHECK(mouse.Move(5, -3) == ResultStatus::ok);
	VHAL_CHECK(ble.notifications.size() == 1);
	if (ble.notifications.size() == 1) {
		const std::array<uint8, 4> expected = { 0x00, 0x05, 0xFD, 0x00 };
		VHAL_CHECK(SameBytes(ble.notifications[0].value, expected));
	}
}


// A move of 200 steps is two reports: 127 and then the 73 that remain.
void TestLargeMoveIsSplitIntoReports() {
	FakeBLEAdapter ble;
	ble.SetStarted(true);
	MouseService hid;
	hid.Register(ble);
	BleMouse mouse(ble, hid.MouseInput());
	hid.MouseInput().GetCharacteristic().onSubscribe(0, true, false);

	VHAL_CHECK(mouse.Move(200, 0) == ResultStatus::ok);
	VHAL_CHECK(ble.notifications.size() == 2);
	if (ble.notifications.size() == 2) {
		const std::array<uint8, 4> first = { 0x00, 0x7F, 0x00, 0x00 };
		const std::array<uint8, 4> second = { 0x00, 0x49, 0x00, 0x00 };
		VHAL_CHECK(SameBytes(ble.notifications[0].value, first));
		VHAL_CHECK(SameBytes(ble.notifications[1].value, second));
	}
}


// A left click is the button down and then up: the buttons are the first byte.
void TestMouseClickReports() {
	FakeBLEAdapter ble;
	ble.SetStarted(true);
	MouseService hid;
	hid.Register(ble);
	BleMouse mouse(ble, hid.MouseInput());
	hid.MouseInput().GetCharacteristic().onSubscribe(0, true, false);

	VHAL_CHECK(mouse.Click(BleMouse::buttonLeft) == ResultStatus::ok);
	VHAL_CHECK(ble.notifications.size() == 2);
	if (ble.notifications.size() == 2) {
		const std::array<uint8, 4> down = { 0x01, 0x00, 0x00, 0x00 };
		const std::array<uint8, 4> up = { 0x00, 0x00, 0x00, 0x00 };
		VHAL_CHECK(SameBytes(ble.notifications[0].value, down));
		VHAL_CHECK(SameBytes(ble.notifications[1].value, up));
	}
	VHAL_CHECK(mouse.Buttons() == 0);
}


// A wheel step of -1 is the byte 0xFF in the wheel field.
void TestMouseWheelReport() {
	FakeBLEAdapter ble;
	ble.SetStarted(true);
	MouseService hid;
	hid.Register(ble);
	BleMouse mouse(ble, hid.MouseInput());
	hid.MouseInput().GetCharacteristic().onSubscribe(0, true, false);

	VHAL_CHECK(mouse.Scroll(-1) == ResultStatus::ok);
	VHAL_CHECK(ble.notifications.size() == 1);
	if (ble.notifications.size() == 1) {
		const std::array<uint8, 4> expected = { 0x00, 0x00, 0x00, 0xFF };
		VHAL_CHECK(SameBytes(ble.notifications[0].value, expected));
	}
}


// A move before a subscription is dropped, so the host that subscribes later does not get it as one jump.
void TestMouseMoveBeforeSubscriptionIsDropped() {
	FakeBLEAdapter ble;
	ble.SetStarted(true);
	MouseService hid;
	hid.Register(ble);
	BleMouse mouse(ble, hid.MouseInput());

	VHAL_CHECK(mouse.Move(10, 0) == ResultStatus::ok);
	VHAL_CHECK(ble.notifyCalls == 0);

	hid.MouseInput().GetCharacteristic().onSubscribe(0, true, false);
	VHAL_CHECK(mouse.Flush() == ResultStatus::ok);
	VHAL_CHECK(ble.notifyCalls == 0);
}


// A refused move keeps the movement pending, and Flush() sends it.
void TestRefusedMoveStaysPending() {
	FakeBLEAdapter ble;
	ble.SetStarted(true);
	MouseService hid;
	hid.Register(ble);
	BleMouse mouse(ble, hid.MouseInput());
	hid.MouseInput().GetCharacteristic().onSubscribe(0, true, false);

	ble.failNotifyCall = 1;
	VHAL_CHECK(mouse.Move(10, 0) == ResultStatus::busy);
	VHAL_CHECK(ble.notifications.empty());

	VHAL_CHECK(mouse.Flush() == ResultStatus::ok);
	VHAL_CHECK(ble.notifications.size() == 1);
	if (ble.notifications.size() == 1) {
		const std::array<uint8, 4> expected = { 0x00, 0x0A, 0x00, 0x00 };
		VHAL_CHECK(SameBytes(ble.notifications[0].value, expected));
	}
}


// A consumer usage is the 16-bit value, little-endian: Volume Up (0x00E9, the MMKEY_VOL_UP define of BLEMultimedia.h) is E9 00, and the
// release is 00 00.
void TestConsumerPressAndReleaseReports() {
	FakeBLEAdapter ble;
	ble.SetStarted(true);
	ConsumerService hid;
	hid.Register(ble);
	BleConsumerControl consumer(ble, hid.ConsumerControlInput());
	hid.ConsumerControlInput().GetCharacteristic().onSubscribe(0, true, false);

	VHAL_CHECK(consumer.Press(0x00E9) == ResultStatus::ok);
	VHAL_CHECK(consumer.Usage() == 0x00E9);
	VHAL_CHECK(ble.notifications.size() == 1);
	if (ble.notifications.size() == 1) {
		const std::array<uint8, 2> volumeUp = { 0xE9, 0x00 };
		VHAL_CHECK(SameBytes(ble.notifications[0].value, volumeUp));
	}

	VHAL_CHECK(consumer.Release() == ResultStatus::ok);
	VHAL_CHECK(ble.notifications.size() == 2);
	if (ble.notifications.size() == 2) {
		const std::array<uint8, 2> none = { 0x00, 0x00 };
		VHAL_CHECK(SameBytes(ble.notifications[1].value, none));
	}
}


// Usage 0 and a usage above 0x03FF are refused: the report range is 0 to 0x03FF, and 0 is the released state.
void TestConsumerRefusesOutOfRangeUsages() {
	FakeBLEAdapter ble;
	ble.SetStarted(true);
	ConsumerService hid;
	hid.Register(ble);
	BleConsumerControl consumer(ble, hid.ConsumerControlInput());
	hid.ConsumerControlInput().GetCharacteristic().onSubscribe(0, true, false);

	VHAL_CHECK(consumer.Press(0) == ResultStatus::invalidParameter);
	VHAL_CHECK(consumer.Press(0x0400) == ResultStatus::invalidParameter);
	VHAL_CHECK(ble.notifyCalls == 0);
}


// The combined device sends each report on its own report ID: the keyboard does not change the mouse's report, and the notifications go to the
// characteristic of the device that sent them.
void TestCombinedDeviceNotifiesItsOwnReport() {
	FakeBLEAdapter ble;
	ble.SetStarted(true);
	AllService hid;
	hid.Register(ble);
	BleKeyboard keyboard(ble, hid.KeyboardInput(), hid.KeyboardOutput());
	BleMouse mouse(ble, hid.MouseInput());
	BleConsumerControl consumer(ble, hid.ConsumerControlInput());
	hid.KeyboardInput().GetCharacteristic().onSubscribe(0, true, false);
	hid.MouseInput().GetCharacteristic().onSubscribe(0, true, false);
	hid.ConsumerControlInput().GetCharacteristic().onSubscribe(0, true, false);

	VHAL_CHECK(keyboard.Press(0x04) == ResultStatus::ok);
	VHAL_CHECK(mouse.Scroll(1) == ResultStatus::ok);
	VHAL_CHECK(consumer.Press(0x00CD) == ResultStatus::ok);
	VHAL_CHECK(ble.notifications.size() == 3);
	if (ble.notifications.size() == 3) {
		VHAL_CHECK(ble.notifications[0].characteristic == &hid.KeyboardInput().GetCharacteristic());
		VHAL_CHECK(ble.notifications[1].characteristic == &hid.MouseInput().GetCharacteristic());
		VHAL_CHECK(ble.notifications[2].characteristic == &hid.ConsumerControlInput().GetCharacteristic());
	}
}


}


int main() {
	TestKeyPressAndReleaseReports();
	TestModifierIsAByteBit();
	TestTypedTextIsPressAndReleasePerCharacter();
	TestSeventhKeyIsErrorRollOver();
	TestLedOutputWriteCallsOnLeds();
	TestNoReportBeforeSubscriptionKeepsTheKeys();
	TestRefusedReportRestoresTheState();
	TestRefusedReleaseKeepsTheKeyHeld();
	TestMouseMoveReport();
	TestLargeMoveIsSplitIntoReports();
	TestMouseClickReports();
	TestMouseWheelReport();
	TestMouseMoveBeforeSubscriptionIsDropped();
	TestRefusedMoveStaysPending();
	TestConsumerPressAndReleaseReports();
	TestConsumerRefusesOutOfRangeUsages();
	TestCombinedDeviceNotifiesItsOwnReport();

	return VhalCheck::Finish("TestBLEHidReports");
}
