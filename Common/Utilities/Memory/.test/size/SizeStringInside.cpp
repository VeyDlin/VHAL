#include <Utilities/DataTypes.h>
#include <Utilities/Memory/String.h>
#include <cstddef>

// One size program of a static String of eight characters. The append past the capacity refuses, so the image holds the storage in
// the string object and no heap code.


void System::Abort(const char*, const char*, uint32) {
}


bool System::IsInterrupt() {
	return false;
}


static Memory::String<8> sizeString;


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
