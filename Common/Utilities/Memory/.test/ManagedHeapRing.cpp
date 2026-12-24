#include <VhalCheck.h>
#include <Utilities/Buffer/RingBuffer.h>
#include <Utilities/Memory/Storage.h>
#include "CellHeapFixture.h"


// Host test of a RingBuffer whose storage is a pinned block of a ManagedHeap. The storage names the heap as a template argument, so
// the heap is a static object. This file is not a Test*.cpp file: the ring buffer header needs the ring buffer shim of the Buffer
// module, which the other host tests of this module do not use (see CMakeLists.txt).


// The heap of the ring. Its manager is constructed before it, in the same translation unit.
static RecordingCellManager ringCells;
static TestHeap ringHeap(ringCells);
using PinnedRing = RingBuffer<int, 4, Memory::PinnedFromHeap<ringHeap>, RingAccess::callerLocked>;


// Push, pop, and the pinned block is back in the manager when the ring is destroyed.
void RingBufferOverPinnedFromManagedHeap() {
	ResetTracking();
	VHAL_CHECK_EQ(ringHeap.UsedBlocks(), 0);

	{
		PinnedRing ring;
		VHAL_CHECK(ring.Push(1) == ResultStatus::ok);
		VHAL_CHECK(ring.Push(2) == ResultStatus::ok);
		VHAL_CHECK(ring.Push(3) == ResultStatus::ok);
		VHAL_CHECK_EQ(ringHeap.UsedBlocks(), 1);
		VHAL_CHECK_EQ(ring.Size(), 3);

		Result<int> first = ring.Pop();
		VHAL_CHECK(first.IsOk());
		VHAL_CHECK_EQ(first.Value(), 1);

		Result<int> second = ring.Pop();
		VHAL_CHECK(second.IsOk());
		VHAL_CHECK_EQ(second.Value(), 2);
		VHAL_CHECK_EQ(ring.Size(), 1);
	}

	VHAL_CHECK_EQ(ringHeap.UsedBlocks(), 0);
	VHAL_CHECK_EQ(ringCells.BusyCells(), 0);
	VHAL_CHECK_EQ(TrackingLock::nestedCount, 0);
}


int main() {
	RingBufferOverPinnedFromManagedHeap();

	return VhalCheck::Finish("ManagedHeapRing");
}
