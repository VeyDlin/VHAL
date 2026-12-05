#include <Utilities/DataTypes.h>
#include <Utilities/Memory/Heap.h>
#include <Utilities/Memory/Vector.h>
#include <cstddef>

// One size program of a Vector<int> over a heap type, called directly with no virtual table.


void System::Abort(const char*, const char*, uint32) {
}


bool System::IsInterrupt() {
	return false;
}


static uint8 sizeArena[512];
static Memory::Heap<> sizeHeap(sizeArena, sizeof(sizeArena));


uint64 SizeRun(const uint8* data, std::size_t length) {
	Memory::Vector<int, 8, Memory::FromHeap<Memory::Heap<>>> values(&sizeHeap);
	for (std::size_t index = 0; index < length; index++) {
		values.PushBack(static_cast<int>(data[index]));
	}

	uint64 sum = 0;
	for (std::size_t index = 0; index < values.Size(); index++) {
		sum += static_cast<uint64>(values[index]);
	}

	return sum;
}
