#include <Utilities/DataTypes.h>
#include <Utilities/Memory/Heap.h>
#include <Utilities/Memory/Vector.h>
#include <cstddef>

// One size program of a Vector<int> over the run-time allocator interface. The vector starts with eight elements and grows with
// each push past them, so the image holds the growth path, the heap and the adapter.


void System::Abort(const char*, const char*, uint32) {
}


bool System::IsInterrupt() {
	return false;
}


static uint8 sizeArena[512];
static Memory::Heap<> sizeHeap(sizeArena, sizeof(sizeArena));
static Memory::AllocatorOf<Memory::Heap<>> sizeAllocator(sizeHeap);


uint64 SizeRun(const uint8* data, std::size_t length) {
	Memory::Vector<int, 8, Memory::FromHeap<>> values(&sizeAllocator);
	for (std::size_t index = 0; index < length; index++) {
		values.PushBack(static_cast<int>(data[index]));
	}

	uint64 sum = 0;
	for (std::size_t index = 0; index < values.Size(); index++) {
		sum += static_cast<uint64>(values[index]);
	}

	return sum;
}
