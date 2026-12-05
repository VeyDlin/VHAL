#include <Utilities/DataTypes.h>
#include <Utilities/Memory/Vector.h>
#include <cstddef>

// One size program of a static Vector<int> of eight elements. The pushes past the capacity refuse, so the image holds the storage
// in the vector object and no heap code.


void System::Abort(const char*, const char*, uint32) {
}


bool System::IsInterrupt() {
	return false;
}


static Memory::Vector<int, 8> sizeVector;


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
