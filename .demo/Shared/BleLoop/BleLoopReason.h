#pragma once
// The reason of a FAIL line, built without the heap. A reason is a text and numbers; it is printed after the name of the case.
#include <Utilities/DataTypes.h>
#include <cstddef>


namespace BleLoop {


class Reason {
private:
	static constexpr std::size_t capacity = 160U;

	// The byte after the text stays zero, so the text is always ended.
	char buffer[capacity + 1U] = {};
	std::size_t length = 0U;


	void Append(char character) {
		if (length < capacity) {
			buffer[length] = character;
			length++;
		}
	}


public:
	// Appends the text. A text that does not fit is cut at the capacity.
	Reason& Text(const char* text) {
		for (std::size_t index = 0U; text[index] != '\0'; index++) {
			Append(text[index]);
		}

		return *this;
	}


	// Appends the number in decimal.
	Reason& Number(uint32 value) {
		char digits[10] = {};
		std::size_t count = 0U;
		do {
			digits[count] = static_cast<char>('0' + value % 10U);
			count++;
			value /= 10U;
		} while (value != 0U);

		while (count > 0U) {
			count--;
			Append(digits[count]);
		}

		return *this;
	}


	// The text, ended with a zero byte.
	const char* Get() const {
		return buffer;
	}
};


}
