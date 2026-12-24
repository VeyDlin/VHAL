#include <Utilities/DataTypes.h>
#include <Utilities/Memory/ManagedHeap.h>
#include <Utilities/Memory/Vector.h>
#include "../CellHeapManager.h"
#include <cstddef>

// One size program of a Vector<int> over a ManagedHeap, through the run-time allocator interface. The manager is CellHeapManager<> of
// the host tests: 32 cells of 32 bytes in a bit map. The vector starts with eight elements and grows with each push past them, so the
// image holds the growth path, the managed heap and the manager.


void System::Abort(const char*, const char*, uint32) {
}


bool System::IsInterrupt() {
	return false;
}


static CellHeapManager<> sizeCells;
static Memory::ManagedHeap<CellHeapManager<>, 8> sizeHeap(sizeCells);


uint64 SizeRun(const uint8* data, std::size_t length) {
	Memory::Vector<int, 8, Memory::FromHeap<>> values(&sizeHeap);
	for (std::size_t index = 0; index < length; index++) {
		values.PushBack(static_cast<int>(data[index]));
	}

	uint64 sum = 0;
	for (std::size_t index = 0; index < values.Size(); index++) {
		sum += static_cast<uint64>(values[index]);
	}

	return sum;
}
