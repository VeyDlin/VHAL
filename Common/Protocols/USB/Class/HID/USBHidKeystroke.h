#pragma once
#include <Utilities/DataTypes.h>


// A key of the US layout: its key code (HID Usage Tables, Keyboard page) and whether Shift has to be held for it.
struct USBHidKeyStroke {
	uint8 keyCode = 0;
	bool shift = false;
};


// Characters that are not a letter or a digit, with their key code and Shift state. Letters and digits are computed.
struct USBHidAsciiEntry {
	char character;
	uint8 keyCode;
	bool shift;
};


inline constexpr USBHidAsciiEntry USBHidAsciiTable[] = {
	{ '\n', 0x28, false },
	{ '\t', 0x2B, false },
	{ ' ', 0x2C, false },
	{ '-', 0x2D, false },
	{ '=', 0x2E, false },
	{ '[', 0x2F, false },
	{ ']', 0x30, false },
	{ '\\', 0x31, false },
	{ ';', 0x33, false },
	{ '\'', 0x34, false },
	{ '`', 0x35, false },
	{ ',', 0x36, false },
	{ '.', 0x37, false },
	{ '/', 0x38, false },
	{ '!', 0x1E, true },
	{ '@', 0x1F, true },
	{ '#', 0x20, true },
	{ '$', 0x21, true },
	{ '%', 0x22, true },
	{ '^', 0x23, true },
	{ '&', 0x24, true },
	{ '*', 0x25, true },
	{ '(', 0x26, true },
	{ ')', 0x27, true },
	{ '_', 0x2D, true },
	{ '+', 0x2E, true },
	{ '{', 0x2F, true },
	{ '}', 0x30, true },
	{ '|', 0x31, true },
	{ ':', 0x33, true },
	{ '"', 0x34, true },
	{ '~', 0x35, true },
	{ '<', 0x36, true },
	{ '>', 0x37, true },
	{ '?', 0x38, true },
};


// The key that types a character on the US layout. Returns false for a character with no key here (any byte outside printable ASCII
// and Tab and Enter), and then stroke is not changed.
constexpr bool USBHidAsciiToKey(char character, USBHidKeyStroke& stroke) {
	if (character >= 'a' && character <= 'z') {
		stroke.keyCode = static_cast<uint8>(0x04 + (character - 'a'));
		stroke.shift = false;
		return true;
	}

	if (character >= 'A' && character <= 'Z') {
		stroke.keyCode = static_cast<uint8>(0x04 + (character - 'A'));
		stroke.shift = true;
		return true;
	}

	if (character >= '1' && character <= '9') {
		stroke.keyCode = static_cast<uint8>(0x1E + (character - '1'));
		stroke.shift = false;
		return true;
	}

	if (character == '0') {
		stroke.keyCode = 0x27;
		stroke.shift = false;
		return true;
	}

	for (const USBHidAsciiEntry& entry : USBHidAsciiTable) {
		if (entry.character == character) {
			stroke.keyCode = entry.keyCode;
			stroke.shift = entry.shift;
			return true;
		}
	}

	return false;
}
