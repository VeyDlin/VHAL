#include <Utilities/DataTypes.h>
#include <Utilities/Memory/String.h>
#include <array>
#include <cstddef>
#include <span>

// One size program of a String over a caller's buffer of nine characters: eight characters and the terminator.


void System::Abort(const char*, const char*, uint32) {
}


bool System::IsInterrupt() {
	return false;
}


static std::array<char, 9> sizeMemory;
static Memory::String<8, Memory::External> sizeString{std::span<char>(sizeMemory)};


uint64 SizeRun(const uint8* data, std::size_t length) {
	sizeString.Append("hello");
	sizeString.Append(" world");
	sizeString.Append(static_cast<char>('0' + (data[0] & 7)));

	uint64 sum = 0;
	for (std::size_t index = 0; index < sizeString.Length(); index++) {
		sum += static_cast<uint64>(static_cast<uint8>(sizeString[index]));
	}

	return sum + length;
}
