#pragma once
#include <Adapter/BLEAdapter.h>
#include <Protocols/BLE/HID/HidReportMap.h>
#include <Protocols/USB/Class/HID/USBHidKeyState.h>
#include <Protocols/USB/Class/HID/USBHidKeystroke.h>
#include <Utilities/Callback/Function.h>
#include <array>
#include <cstddef>


// A keyboard over HID over GATT. It has the key bookkeeping of HidKeyboard (USBHidKeyState): a modifier byte, up to 32 held keys, six key
// slots in the report and ErrorRollOver past six keys. Each change sends the whole report as a notification of the input report, so the
// report is the state after the change.
//
// A refused notification (busy) restores the state the change started from, so the caller retries. Tap() is a press and then a release:
// when the release is refused, the key stays held and Release() sends it again. TypeText() types as many characters as the notifications
// take. With no subscribed host nothing is sent, but the state still changes, so the host that subscribes next gets the keys held.
//
// The host's LED output report comes to onLeds, in the BLE host task. The keyboard writes the output characteristic's onWrite, so create it
// once, before the radio starts, and keep it alive as long as the radio.
class BleKeyboard {
public:
	static constexpr uint8 leftControl = 0x01;
	static constexpr uint8 leftShift = 0x02;
	static constexpr uint8 leftAlt = 0x04;
	static constexpr uint8 leftGui = 0x08;
	static constexpr std::size_t maxHeldKeys = 32;

	// The five LED bits: bit 0 Num Lock, bit 1 Caps Lock, bit 2 Scroll Lock, bit 3 Compose, bit 4 Kana.
	Callback::Function<void(uint8 leds)> onLeds;


private:
	using Keys = USBHidKeyState<maxHeldKeys>;

	static constexpr uint8 ledMask = 0x1F;
	static_assert(HidReportLengths::keyboardInput == Keys::BootReportLength, "BLE HID: the keyboard report is the boot report");

	BLEAdapter& ble;
	HidKeyboardInputReport& input;
	HidKeyboardOutputReport& output;
	Keys keys;
	uint8 leds = 0;


public:
	BleKeyboard(BLEAdapter& adapter, HidKeyboardInputReport& inputReport, HidKeyboardOutputReport& outputReport)
		: ble(adapter), input(inputReport), output(outputReport) {
		output.GetCharacteristic().onWrite = [this](BLEAdapter::ConnectionHandle /*connection*/) {
			OnOutputWrite();
		};
	}


	// Presses a key or a modifier and sends the report. Pressing a key that is held is a no-op.
	ResultStatus Press(uint8 keyCode) {
		if (Keys::IsModifierKey(keyCode)) {
			uint8 bit = Keys::ModifierBit(keyCode);
			if ((keys.Modifiers() & bit) != 0) {
				return ResultStatus::ok;
			}

			Keys::Snapshot previous = keys.Save();
			keys.SetModifiers(static_cast<uint8>(keys.Modifiers() | bit));
			return Commit(previous);
		}

		if (!Keys::IsKeyCode(keyCode)) {
			return ResultStatus::invalidParameter;
		}

		if (keys.IsHeld(keyCode)) {
			return ResultStatus::ok;
		}

		if (keys.IsFull()) {
			return ResultStatus::outOfMemory;
		}

		Keys::Snapshot previous = keys.Save();
		keys.AddHeld(keyCode);
		return Commit(previous);
	}


	// Releases a key or a modifier and sends the report. Releasing a key that is not held is a no-op.
	ResultStatus Release(uint8 keyCode) {
		if (Keys::IsModifierKey(keyCode)) {
			uint8 bit = Keys::ModifierBit(keyCode);
			if ((keys.Modifiers() & bit) == 0) {
				return ResultStatus::ok;
			}

			Keys::Snapshot previous = keys.Save();
			keys.SetModifiers(static_cast<uint8>(keys.Modifiers() & ~bit));
			return Commit(previous);
		}

		if (!keys.IsHeld(keyCode)) {
			return ResultStatus::ok;
		}

		Keys::Snapshot previous = keys.Save();
		keys.RemoveHeld(keyCode);
		return Commit(previous);
	}


	// Releases every key and every modifier with one report.
	ResultStatus ReleaseAll() {
		if (keys.Modifiers() == 0 && keys.HeldCount() == 0) {
			return ResultStatus::ok;
		}

		Keys::Snapshot previous = keys.Save();
		keys.SetModifiers(0);
		keys.ClearHeld();
		return Commit(previous);
	}


	// Sets the modifier byte (leftControl, leftShift, ... as the bits of the report) and sends the report.
	ResultStatus SetModifiers(uint8 mask) {
		if (mask == keys.Modifiers()) {
			return ResultStatus::ok;
		}

		Keys::Snapshot previous = keys.Save();
		keys.SetModifiers(mask);
		return Commit(previous);
	}


	// Presses the key with the modifiers and releases it: two reports. The press carries the held modifiers plus tapModifiers, and the
	// release carries the held modifiers. A key that is held already is refused.
	ResultStatus Tap(uint8 keyCode, uint8 tapModifiers) {
		return TapWith(keyCode, static_cast<uint8>(keys.Modifiers() | tapModifiers));
	}


	// Types the text on the US layout, one tap per character, with the modifiers the character's key needs (Shift or none). The modifiers the
	// user holds are not added. Typing stops at the first character with no key, at a character whose key is held, and at the first refused
	// report. Returns the number of characters typed.
	std::size_t TypeText(const char* text) {
		std::size_t typed = 0;
		if (text == nullptr) {
			return 0;
		}

		for (const char* cursor = text; *cursor != '\0'; cursor++) {
			USBHidKeyStroke stroke;
			if (!USBHidAsciiToKey(*cursor, stroke)) {
				break;
			}

			uint8 pressModifiers = stroke.shift ? leftShift : static_cast<uint8>(0);
			if (TapWith(stroke.keyCode, pressModifiers) != ResultStatus::ok) {
				break;
			}

			typed++;
		}

		return typed;
	}


	uint8 Modifiers() const {
		return keys.Modifiers();
	}


	bool IsHeld(uint8 keyCode) const {
		return keys.IsHeld(keyCode);
	}


	// The LED bits the host last sent.
	uint8 Leds() const {
		return leds;
	}


private:
	ResultStatus TapWith(uint8 keyCode, uint8 pressModifiers) {
		if (!Keys::IsKeyCode(keyCode) || keys.IsHeld(keyCode)) {
			return ResultStatus::invalidParameter;
		}

		if (keys.IsFull()) {
			return ResultStatus::outOfMemory;
		}

		Keys::Snapshot previous = keys.Save();
		keys.SetModifiers(pressModifiers);
		keys.AddHeld(keyCode);
		ResultStatus status = Send();
		if (status != ResultStatus::ok) {
			keys.Restore(previous);
			return status;
		}

		Keys::Snapshot pressed = keys.Save();
		keys.SetModifiers(previous.modifiers);
		keys.RemoveHeld(keyCode);
		status = Send();
		if (status != ResultStatus::ok) {
			keys.Restore(pressed);
		}

		return status;
	}


	// Sends the current state. A refused notification restores the state the change started from.
	ResultStatus Commit(const Keys::Snapshot& previous) {
		ResultStatus status = Send();
		if (status != ResultStatus::ok) {
			keys.Restore(previous);
		}

		return status;
	}


	ResultStatus Send() {
		std::array<uint8, Keys::BootReportLength> report = keys.Report();
		return input.Send(ble, report);
	}


	void OnOutputWrite() {
		BLEAdapter::Characteristic& characteristic = output.GetCharacteristic();
		if (characteristic.GetLength() == 0) {
			return;
		}

		uint8 value = static_cast<uint8>(characteristic.GetValue()[0] & ledMask);
		if (value == leds) {
			return;
		}

		leds = value;
		if (onLeds) {
			onLeds(value);
		}
	}
};
