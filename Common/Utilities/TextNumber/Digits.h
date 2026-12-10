#pragma once
#include <cstdint>


// The one definition of a digit character, for every module that reads or writes a number in a base up to 36. Parsers, formatters
// and the hex text of USB, HTTP, WebSocket, JSON and regular expressions all use these, so a digit has one meaning everywhere.
// Both are constexpr and use no table, so they cost no flash.


// The value of character as a digit of base, or -1 when it is not one. Digits are 0 to 9, then A to F or a to f (either case),
// then G to Z or g to z (either case) for the values 16 to 35, which only a base above 16 accepts.
// A character is a digit only when its value is below base, so DigitValue('a', 10) is -1 and DigitValue('a', 16) is 10.
constexpr int DigitValue(char character, uint8_t base) {
	int value = -1;
	if (character >= '0' && character <= '9') {
		value = character - '0';
	} else if (character >= 'a' && character <= 'z') {
		value = character - 'a' + 10;
	} else if (character >= 'A' && character <= 'Z') {
		value = character - 'A' + 10;
	}

	// -1 stays -1 for every base, because it is below any base
	return value < base ? value : -1;
}


// The character of value as a digit of base: '0' to '9', then 'A' to 'F' or 'a' to 'f' and, above 16, 'G' to 'Z' or 'g' to 'z'.
// A value at or above base has no digit and gives '\0', so a caller that could pass one must check it first. The base defaults
// to 16, so a call with two arguments keeps the hexadecimal meaning it always had.
constexpr char DigitCharacter(uint8_t value, bool uppercase, uint8_t base = 16) {
	if (value >= base) {
		return '\0';
	}

	if (value < 10) {
		return static_cast<char>('0' + value);
	}

	char firstLetter = uppercase ? 'A' : 'a';
	return static_cast<char>(firstLetter + (value - 10));
}
