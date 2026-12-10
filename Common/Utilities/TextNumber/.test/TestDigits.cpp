#include <Utilities/TextNumber/Digits.h>
#include <cstdint>
#include <cstdio>

// Host tests for DigitValue and DigitCharacter: every base from 2 to 16, every one of the 256 characters, both letter cases, the
// characters that are not digits, and the values above 15 that have no digit. The expected results come from a table written out
// here, not from the functions under test.
// The compile-time cases fail the build itself, before any test runs.


namespace {


int failureCount = 0;


const char kUpperDigits[] = "0123456789ABCDEF";
const char kLowerDigits[] = "0123456789abcdef";


void ExpectInt(int actual, int expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestDigits.cpp:%d: %s is %d, expected %d\n", line, expression, actual, expected);
	}
}


void ExpectChar(char actual, char expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestDigits.cpp:%d: %s is %d, expected %d\n", line, expression,
			static_cast<int>(actual), static_cast<int>(expected));
	}
}


#define DIGIT_INT(actual, expected) ExpectInt((actual), (expected), #actual, __LINE__)
#define DIGIT_CHAR(actual, expected) ExpectChar((actual), (expected), #actual, __LINE__)


// The value of a character as a hexadecimal digit, from the table above: 0 to 15, or -1 for a character that is not one.
int ReferenceHexValue(char character) {
	for (int index = 0; index < 16; index++) {
		if (kUpperDigits[index] == character || kLowerDigits[index] == character) {
			return index;
		}
	}

	return -1;
}


// Compile-time cases: the examples a caller reads, and the edges of the rule (a digit must be below the base).
static_assert(DigitValue('0', 2) == 0);
static_assert(DigitValue('1', 2) == 1);
static_assert(DigitValue('2', 2) == -1);
static_assert(DigitValue('9', 10) == 9);
static_assert(DigitValue('a', 10) == -1);
static_assert(DigitValue('A', 16) == 10);
static_assert(DigitValue('f', 16) == 15);
static_assert(DigitValue('F', 16) == 15);
static_assert(DigitValue('g', 16) == -1);
static_assert(DigitValue('G', 36) == 16);
static_assert(DigitValue('z', 36) == 35);
static_assert(DigitValue('Z', 35) == -1);
static_assert(DigitCharacter(16, true, 36) == 'G');
static_assert(DigitCharacter(35, false, 36) == 'z');
static_assert(DigitCharacter(36, true, 36) == '\0');
static_assert(DigitValue(' ', 16) == -1);
static_assert(DigitCharacter(0, true) == '0');
static_assert(DigitCharacter(10, true) == 'A');
static_assert(DigitCharacter(10, false) == 'a');
static_assert(DigitCharacter(15, true) == 'F');
static_assert(DigitCharacter(16, true) == '\0');


void TestEveryBaseAndCharacter() {
	for (int base = 2; base <= 16; base++) {
		for (int code = 0; code < 256; code++) {
			char character = static_cast<char>(code);
			int referenceValue = ReferenceHexValue(character);
			int expected = (referenceValue >= 0 && referenceValue < base) ? referenceValue : -1;
			ExpectInt(DigitValue(character, static_cast<uint8_t>(base)), expected, "DigitValue(character, base)", __LINE__);
		}
	}
}


void TestCharacterOfEveryValue() {
	for (int value = 0; value < 16; value++) {
		DIGIT_CHAR(DigitCharacter(static_cast<uint8_t>(value), true), kUpperDigits[value]);
		DIGIT_CHAR(DigitCharacter(static_cast<uint8_t>(value), false), kLowerDigits[value]);
	}
}


void TestNoDigitAboveFifteen() {
	for (int value = 16; value < 256; value++) {
		DIGIT_CHAR(DigitCharacter(static_cast<uint8_t>(value), true), '\0');
		DIGIT_CHAR(DigitCharacter(static_cast<uint8_t>(value), false), '\0');
	}
}


void TestRoundTrip() {
	for (int value = 0; value < 16; value++) {
		DIGIT_INT(DigitValue(DigitCharacter(static_cast<uint8_t>(value), true), 16), value);
		DIGIT_INT(DigitValue(DigitCharacter(static_cast<uint8_t>(value), false), 16), value);
	}
}


void TestInvalidCharacters() {
	DIGIT_INT(DigitValue('\0', 16), -1);
	DIGIT_INT(DigitValue('-', 16), -1);
	DIGIT_INT(DigitValue('+', 16), -1);
	DIGIT_INT(DigitValue('x', 16), -1);
	DIGIT_INT(DigitValue('G', 16), -1);
	DIGIT_INT(DigitValue('g', 16), -1);
	DIGIT_INT(DigitValue('Z', 16), -1);
	DIGIT_INT(DigitValue('@', 16), -1);
	DIGIT_INT(DigitValue('`', 16), -1);
	DIGIT_INT(DigitValue(static_cast<char>(0xE6), 16), -1);
}


}


// The digits of base 36 in order, upper case. The lower case of each is the same letter in the other case.
const char kBase36Digits[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ";


// Every base from 17 to 36: a character is a digit of the base exactly when its value, from the table, is below the base.
void TestEveryBase36Character() {
	for (int base = 17; base <= 36; base++) {
		for (int code = 0; code < 256; code++) {
			char character = static_cast<char>(code);
			int referenceValue = -1;
			for (int index = 0; index < 36; index++) {
				if (kBase36Digits[index] == character || (index >= 10 && kBase36Digits[index] + 32 == character)) {
					referenceValue = index;
					break;
				}
			}

			int expected = (referenceValue >= 0 && referenceValue < base) ? referenceValue : -1;
			ExpectInt(DigitValue(character, static_cast<uint8_t>(base)), expected, "DigitValue(character, base 36)", __LINE__);
		}
	}
}


void TestCharacterOfEveryBase36Value() {
	for (int value = 0; value < 36; value++) {
		DIGIT_CHAR(DigitCharacter(static_cast<uint8_t>(value), true, 36), kBase36Digits[value]);
		if (value >= 10) {
			DIGIT_CHAR(DigitCharacter(static_cast<uint8_t>(value), false, 36), static_cast<char>(kBase36Digits[value] + 32));
		}
	}

	for (int value = 36; value < 256; value++) {
		DIGIT_CHAR(DigitCharacter(static_cast<uint8_t>(value), true, 36), '\0');
	}
}


// The default base of DigitCharacter stays 16, so a value of 16 to 35 has no digit in the two-argument form.
void TestBaseSixteenIsTheDefault() {
	for (int value = 0; value < 256; value++) {
		DIGIT_CHAR(DigitCharacter(static_cast<uint8_t>(value), true), DigitCharacter(static_cast<uint8_t>(value), true, 16));
	}
}


int main() {
	TestEveryBase36Character();
	TestCharacterOfEveryBase36Value();
	TestBaseSixteenIsTheDefault();
	TestEveryBaseAndCharacter();
	TestCharacterOfEveryValue();
	TestNoDigitAboveFifteen();
	TestRoundTrip();
	TestInvalidCharacters();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestDigits: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestDigits: all checks passed\n");
	return 0;
}
