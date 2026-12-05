#include <Utilities/DataTypes.h>
#include <Utilities/Memory/Vector.h>
#include <array>
#include <cstddef>
#include <span>

// One size program of a Vector<int> over a caller's buffer of eight elements. The vector object holds a pointer and the span size,
// and the elements are the caller's array.


void System::Abort(const char*, const char*, uint32) {
}


bool System::IsInterrupt() {
	return false;
}


static std::array<int, 8> sizeMemory;
static Memory::Vector<int, 8, Memory::External> sizeVector{std::span<int>(sizeMemory)};


uint64 SizeRun(const uint8* data, std::size_t length) {
	for (std::size_t index = 0; index < length; index++) {
		sizeVector.PushBack(static_cast<int>(data[index]));
	}

	uint64 sum = 0;
	for (std::size_t index = 0; index < sizeVector.Size(); index++) {
		sum += static_cast<uint64>(sizeVector[index]);
	}

	return sum;
}
