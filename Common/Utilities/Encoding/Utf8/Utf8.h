#pragma once
#include <Utilities/DataTypes.h>
#include <string_view>


// UTF-8 as RFC 3629 defines it: one to four bytes per character, the code points U+0000 to U+10FFFF, no overlong forms and no
// encoded surrogates. Validator checks a text one byte at a time, and it resumes across fragments and socket reads, so invalid text
// is found early. IsValid checks a complete text. Both are constant expressions.
class Utf8 {
public:
	// Incremental check. Feed takes the next byte and returns false at the first byte that cannot continue a valid text. Complete is
	// true when no character is left open.
	struct Validator {
		uint8 needed = 0;
		uint8 lowest = 0x80;
		uint8 highest = 0xBF;


		constexpr bool Feed(uint8 byte) {
			if (needed == 0) {
				if (byte < 0x80) {
					return true;
				}

				if (byte >= 0xC2 && byte <= 0xDF) {
					needed = 1;
				} else if (byte == 0xE0) {
					needed = 2;
					lowest = 0xA0;
				} else if ((byte >= 0xE1 && byte <= 0xEC) || byte == 0xEE || byte == 0xEF) {
					needed = 2;
				} else if (byte == 0xED) {
					needed = 2;
					highest = 0x9F;
				} else if (byte == 0xF0) {
					needed = 3;
					lowest = 0x90;
				} else if (byte >= 0xF1 && byte <= 0xF3) {
					needed = 3;
				} else if (byte == 0xF4) {
					needed = 3;
					highest = 0x8F;
				} else {
					return false;
				}

				return true;
			}

			if (byte < lowest || byte > highest) {
				return false;
			}

			needed--;
			lowest = 0x80;
			highest = 0xBF;
			return true;
		}


		constexpr bool Complete() const {
			return needed == 0;
		}
	};


	// True when text is well-formed UTF-8 from its first byte to its last.
	static constexpr bool IsValid(std::string_view text) {
		Validator checker;
		for (char character : text) {
			if (!checker.Feed(static_cast<uint8>(character))) {
				return false;
			}
		}

		return checker.Complete();
	}
};
