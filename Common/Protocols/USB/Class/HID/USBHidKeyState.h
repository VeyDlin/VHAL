#pragma once
#include <Utilities/DataTypes.h>
#include <array>
#include <cstddef>


// The keys a keyboard holds: the modifier byte, and the held keys in the order they were pressed. It is the state of a boot keyboard
// without a transport. HidKeyboard sends the report through the HID function, and the BLE keyboard sends it as a notification, so both
// keep the same key bookkeeping here.
//
// The report is the boot report: the modifier byte, a reserved byte, and six key slots. A seventh held key makes every slot ErrorRollOver
// until a key is released. A change is applied to the state first; Save() and Restore() let the caller undo it when the report that
// carries it is refused.
template<std::size_t MaxHeldKeys>
class USBHidKeyState {
public:
	static constexpr uint8 ErrorRollOver = 0x01;
	static constexpr uint8 ModifierFirstKey = 0xE0;
	static constexpr uint8 ModifierLastKey = 0xE7;
	static constexpr std::size_t KeySlots = 6;
	static constexpr std::size_t BootReportLength = 8;


	struct Snapshot {
		uint8 modifiers = 0;
		std::array<uint8, MaxHeldKeys> held{};
		std::size_t heldCount = 0;
	};


private:
	// The keyboard page's key usages: 0x04 (a) up to 0xDD. 0x01 to 0x03 are the error codes of the report and 0xDE and 0xDF are
	// reserved, so the range is not the whole byte; the modifiers are the usages above it, and they go through the modifier byte.
	static constexpr uint8 FirstKeyCode = 0x04;
	static constexpr uint8 LastKeyCode = 0xDD;

	uint8 modifiers = 0;
	std::array<uint8, MaxHeldKeys> held{};
	std::size_t heldCount = 0;


public:
	static bool IsModifierKey(uint8 keyCode) {
		return keyCode >= ModifierFirstKey && keyCode <= ModifierLastKey;
	}


	// A key of the report's key array: a usage of the keyboard page. The error codes below 0x04 and the modifiers above the page are refused.
	static bool IsKeyCode(uint8 keyCode) {
		return keyCode >= FirstKeyCode && keyCode <= LastKeyCode;
	}


	// The bit of the modifier byte of a modifier key (0xE0 is bit 0).
	static uint8 ModifierBit(uint8 keyCode) {
		return static_cast<uint8>(1u << (keyCode - ModifierFirstKey));
	}


	uint8 Modifiers() const {
		return modifiers;
	}


	void SetModifiers(uint8 mask) {
		modifiers = mask;
	}


	std::size_t HeldCount() const {
		return heldCount;
	}


	bool IsFull() const {
		return heldCount == MaxHeldKeys;
	}


	bool IsHeld(uint8 keyCode) const {
		for (std::size_t index = 0; index < heldCount; index++) {
			if (held[index] == keyCode) {
				return true;
			}
		}

		return false;
	}


	// The caller checks IsFull() and IsHeld() first.
	void AddHeld(uint8 keyCode) {
		held[heldCount] = keyCode;
		heldCount++;
	}


	// Removes the key and keeps the order of the others, so the report's key slots keep the order of the presses.
	void RemoveHeld(uint8 keyCode) {
		for (std::size_t index = 0; index < heldCount; index++) {
			if (held[index] == keyCode) {
				for (std::size_t move = index; move + 1 < heldCount; move++) {
					held[move] = held[move + 1];
				}

				heldCount--;
				return;
			}
		}
	}


	void ClearHeld() {
		heldCount = 0;
	}


	Snapshot Save() const {
		Snapshot state;
		state.modifiers = modifiers;
		state.held = held;
		state.heldCount = heldCount;
		return state;
	}


	void Restore(const Snapshot& state) {
		modifiers = state.modifiers;
		held = state.held;
		heldCount = state.heldCount;
	}


	// The boot report of the current state.
	std::array<uint8, BootReportLength> Report() const {
		std::array<uint8, BootReportLength> report{};
		report[0] = modifiers;
		if (heldCount > KeySlots) {
			for (std::size_t index = 0; index < KeySlots; index++) {
				report[2 + index] = ErrorRollOver;
			}
		} else {
			for (std::size_t index = 0; index < heldCount; index++) {
				report[2 + index] = held[index];
			}
		}

		return report;
	}
};
