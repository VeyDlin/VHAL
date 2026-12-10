#pragma once
#include <Protocols/USB/Class/HID/HidFunction.h>
#include <Protocols/USB/Class/HID/USBHidKeyState.h>
#include <Protocols/USB/Class/HID/USBHidKeystroke.h>
#include <Utilities/Callback/Delegate.h>
#include <array>
#include <cstddef>
#include <span>


// Keyboard on a boot keyboard interface (USBHidReportBuilder::BootKeyboard()). It keeps the modifiers and the held keys and sends a
// full report with each change: the report is the state after the change, so a report that waits in the queue is never out of date
// at its send. Key codes of the modifier range (0xE0 to 0xE7) change the modifier byte. Up to six keys are reported; a seventh held
// key makes the report ErrorRollOver (every key slot 0x01) until a key is released.
//
// Each call returns the status of its report. When the queue is full the call returns busy and leaves the state as it was, so the
// caller can retry. Tap() needs two free places, one for the press and one for the release, and TypeText() types as many characters
// as the queue has room for.
//
// The LED byte of the host's output report is kept, and LedDelegate runs in interrupt context when it changes. The keyboard registers
// itself as the function's output delegate, so output reports reach LedDelegate and not a delegate of the application. The constructor
// cannot report a refusal: the registration is refused once the function is configured, and then LEDs are never delivered. Create the
// keyboard with the function and before the device starts, and keep it alive for as long as the function is, since the function holds
// a delegate to it.
template<std::size_t QueueDepth>
class HidKeyboard {
public:
	// Called in interrupt context with the five LED bits: bit 0 Num Lock, bit 1 Caps Lock, bit 2 Scroll Lock, bit 3 Compose, bit 4 Kana.
	using LedDelegate = Callback::Delegate<void(uint8 leds)>;


	static constexpr uint8 LeftControl = 0x01;
	static constexpr uint8 LeftShift = 0x02;
	static constexpr uint8 LeftAlt = 0x04;
	static constexpr uint8 LeftGui = 0x08;
	static constexpr uint8 ErrorRollOver = 0x01;
	static constexpr uint8 ModifierFirstKey = 0xE0;
	static constexpr uint8 ModifierLastKey = 0xE7;
	static constexpr std::size_t MaxHeldKeys = 32;
	static constexpr std::size_t KeySlots = 6;


private:
	using Keys = USBHidKeyState<MaxHeldKeys>;

	static constexpr uint8 LedMask = 0x1F;


	HidFunction<QueueDepth>& hid;
	Keys keys;
	uint8 leds = 0;
	LedDelegate ledDelegate;


public:
	explicit HidKeyboard(HidFunction<QueueDepth>& function)
		: hid(function) {
		hid.SetOutputDelegate(HidFunction<QueueDepth>::OutputDelegate::template Bind<HidKeyboard, &HidKeyboard::OnOutputReport>(this));
	}


	// Presses a key or a modifier and sends the report. Pressing a key that is held is a no-op.
	ResultStatus Press(uint8 keyCode) {
		if (Keys::IsModifierKey(keyCode)) {
			uint8 bit = Keys::ModifierBit(keyCode);
			if ((keys.Modifiers() & bit) != 0) {
				return ResultStatus::ok;
			}

			typename Keys::Snapshot previous = keys.Save();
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

		typename Keys::Snapshot previous = keys.Save();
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

			typename Keys::Snapshot previous = keys.Save();
			keys.SetModifiers(static_cast<uint8>(keys.Modifiers() & ~bit));
			return Commit(previous);
		}

		if (!keys.IsHeld(keyCode)) {
			return ResultStatus::ok;
		}

		typename Keys::Snapshot previous = keys.Save();
		keys.RemoveHeld(keyCode);
		return Commit(previous);
	}


	// Releases every key and every modifier with one report.
	ResultStatus ReleaseAll() {
		if (keys.Modifiers() == 0 && keys.HeldCount() == 0) {
			return ResultStatus::ok;
		}

		typename Keys::Snapshot previous = keys.Save();
		keys.SetModifiers(0);
		keys.ClearHeld();
		return Commit(previous);
	}


	// Sets the modifier byte (LeftControl, LeftShift, ... as the bits of the report) and sends the report.
	ResultStatus SetModifiers(uint8 mask) {
		if (mask == keys.Modifiers()) {
			return ResultStatus::ok;
		}

		typename Keys::Snapshot previous = keys.Save();
		keys.SetModifiers(mask);
		return Commit(previous);
	}


	// Presses the key with the modifiers and releases it again: two reports, the press and the release. The press carries the modifiers
	// the keyboard holds plus tapModifiers; the release report carries the modifiers the keyboard had before. A key that is held already
	// is refused.
	ResultStatus Tap(uint8 keyCode, uint8 tapModifiers) {
		return TapWith(keyCode, static_cast<uint8>(keys.Modifiers() | tapModifiers));
	}


	// Types the text on the US layout, one tap per character. A character is pressed with exactly the modifiers its key needs: Shift for
	// the upper case and the shifted symbols, none otherwise. The modifiers the user holds are not added, so Ctrl held types the plain
	// key. The release restores them. Typing stops at the first character with no key (such as a non-ASCII byte or a carriage return),
	// at a character whose key is held (a tap would release it), and at the first character that does not fit the queue. Returns the
	// number of characters typed.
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

			uint8 pressModifiers = stroke.shift ? LeftShift : static_cast<uint8>(0);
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


	// The LED bits the host last sent.
	uint8 Leds() const {
		return leds;
	}


	// Set before the device starts.
	void SetLedDelegate(LedDelegate value) {
		ledDelegate = value;
	}


private:
	// The press report carries pressModifiers, and the release report carries the modifiers the keyboard had before the tap.
	ResultStatus TapWith(uint8 keyCode, uint8 pressModifiers) {
		if (!Keys::IsKeyCode(keyCode) || keys.IsHeld(keyCode)) {
			return ResultStatus::invalidParameter;
		}

		if (keys.IsFull()) {
			return ResultStatus::outOfMemory;
		}

		if (hid.FreeSlots() < 2) {
			return ResultStatus::busy;
		}

		typename Keys::Snapshot previous = keys.Save();
		keys.SetModifiers(pressModifiers);
		keys.AddHeld(keyCode);
		ResultStatus status = Send();
		if (status != ResultStatus::ok) {
			keys.Restore(previous);
			return status;
		}

		keys.SetModifiers(previous.modifiers);
		keys.RemoveHeld(keyCode);
		return Send();
	}


	// Sends the current state. A refused report restores the state the change started from.
	ResultStatus Commit(const typename Keys::Snapshot& previous) {
		ResultStatus status = Send();
		if (status != ResultStatus::ok) {
			keys.Restore(previous);
		}

		return status;
	}


	ResultStatus Send() {
		std::array<uint8, Keys::BootReportLength> report = keys.Report();
		return hid.SendReport(report);
	}


	void OnOutputReport(std::span<const uint8> report) {
		if (report.empty()) {
			return;
		}

		uint8 value = static_cast<uint8>(report[0] & LedMask);
		if (value == leds) {
			return;
		}

		leds = value;
		if (ledDelegate) {
			ledDelegate(value);
		}
	}
};
