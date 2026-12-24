#include <VhalCheck.h>
#include <Utilities/Memory/Heap.h>
#include <Utilities/Memory/IPinnedAllocator.h>
#include <Utilities/Memory/ManagedHeap.h>
#include <Utilities/Memory/SharedPtr.h>
#include <Utilities/Memory/Storage.h>
#include <Utilities/Memory/String.h>
#include <Utilities/Memory/Vector.h>
#include "CellHeapFixture.h"
#include "SimCheck.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <new>
#include <string_view>


// Host tests of ManagedHeap over the RecordingCellManager of CellHeapFixture.h. The RingBuffer test is in ManagedHeapRing.cpp.


// The buffer of the Memory::Heap that a test gives a handle to, so that a handle of another allocator is in the test.
alignas(8) static inline std::uint8_t plainBuffer[1024] = {};


// A String and a growing Vector over FromHeap<> hold their values, and their blocks are back in the manager when they are destroyed.
void StringAndVectorOverFromHeapHoldValuesAndReturnBlocks() {
	ResetTracking();
	RecordingCellManager cells;
	TestHeap heap(cells);

	{
		Memory::String<16, Memory::FromHeap<>> text("hello", &heap);
		VHAL_CHECK_EQ(text.Length(), 5);
		VHAL_CHECK_EQ(std::string_view(text.Data()), std::string_view("hello"));
		VHAL_CHECK_EQ(heap.UsedBlocks(), 1);
	}
	VHAL_CHECK_EQ(heap.UsedBlocks(), 0);
	VHAL_CHECK_EQ(cells.BusyCells(), 0);

	{
		Memory::Vector<int, 2, Memory::FromHeap<>> values(&heap);
		for (int index = 0; index < 40; index++) {
			VHAL_CHECK(values.PushBack(index * 3) == ResultStatus::ok);
		}
		VHAL_CHECK_EQ(values.Size(), 40);
		for (std::size_t index = 0; index < values.Size(); index++) {
			VHAL_CHECK_EQ(values[index], static_cast<int>(index) * 3);
		}
		VHAL_CHECK_EQ(heap.UsedBlocks(), 1);
	}
	VHAL_CHECK_EQ(heap.UsedBlocks(), 0);
	VHAL_CHECK_EQ(cells.BusyCells(), 0);
	VHAL_CHECK_EQ(TrackingLock::nestedCount, 0);
}


// The same over the heap type itself: a Vector and a SharedPtr name TestHeap as their allocator.
void VectorAndSharedPtrOverTheHeapTypeHoldValues() {
	ResetTracking();
	RecordingCellManager cells;
	TestHeap heap(cells);

	{
		Memory::Vector<int, 4, Memory::FromHeap<TestHeap>> values(&heap);
		for (int index = 0; index < 20; index++) {
			VHAL_CHECK(values.PushBack(index + 100) == ResultStatus::ok);
		}
		VHAL_CHECK_EQ(values.Size(), 20);
		VHAL_CHECK_EQ(values[0], 100);
		VHAL_CHECK_EQ(values[19], 119);
	}
	VHAL_CHECK_EQ(heap.UsedBlocks(), 0);

	{
		Memory::SharedPtr<int, TestHeap> shared = Memory::AllocateShared<int, TestHeap>(&heap, 7);
		VHAL_CHECK(static_cast<bool>(shared));
		VHAL_CHECK_EQ(*shared, 7);
		VHAL_CHECK_EQ(shared.UseCount(), 1);
		VHAL_CHECK_EQ(heap.UsedBlocks(), 1);
	}
	VHAL_CHECK_EQ(heap.UsedBlocks(), 0);
	VHAL_CHECK_EQ(cells.BusyCells(), 0);
}


// A full table refuses a request before the manager is asked, runs the out-of-memory policy once and outside the lock.
void FullTableRefusesWithoutAskingTheManager() {
	ResetTracking();
	RecordingCellManager cells;
	SmallHeap heap(cells);

	Memory::Handle first = heap.Allocate(8);
	Memory::Handle second = heap.Allocate(8);
	VHAL_CHECK(first.IsValid());
	VHAL_CHECK(second.IsValid());

	std::size_t takesBefore = cells.takeCount;
	Memory::Handle third = heap.Allocate(8);
	VHAL_CHECK(!third.IsValid());
	VHAL_CHECK_EQ(cells.takeCount, takesBefore);
	VHAL_CHECK_EQ(CountingOom::notifyCount, 1);
	VHAL_CHECK(!CountingOom::heldAtNotify);

	void* pinned = heap.AllocatePinned(8, 8);
	VHAL_CHECK(pinned == nullptr);
	VHAL_CHECK_EQ(cells.takeCount, takesBefore);
	VHAL_CHECK_EQ(CountingOom::notifyCount, 2);

	heap.Deallocate(first);
	Memory::Handle fourth = heap.Allocate(8);
	VHAL_CHECK(fourth.IsValid());
	VHAL_CHECK_EQ(CountingOom::notifyCount, 2);
	VHAL_CHECK_EQ(TrackingLock::nestedCount, 0);
}


// A refusing manager refuses Allocate, Reallocate and AllocatePinned, asks it each time, and leaves a valid block valid.
void RefusingManagerRefusesEveryPath() {
	ResetTracking();
	RecordingCellManager cells;
	TestHeap heap(cells);

	Memory::Handle kept = heap.Allocate(8);
	VHAL_CHECK(kept.IsValid());
	std::uint8_t* bytes = static_cast<std::uint8_t*>(kept.Data());
	std::memset(bytes, 0x42, 8);

	cells.refuse = true;
	std::size_t takesBefore = cells.takeCount;
	std::size_t notifiesBefore = CountingOom::notifyCount;

	Memory::Handle refusedAllocate = heap.Allocate(8);
	VHAL_CHECK(!refusedAllocate.IsValid());

	Memory::Handle refusedGrowth = heap.Reallocate(kept, 64);
	VHAL_CHECK(!refusedGrowth.IsValid());
	VHAL_CHECK(kept.IsValid());
	VHAL_CHECK_EQ(kept.Size(), 8);
	VHAL_CHECK_EQ(bytes[0], 0x42);
	VHAL_CHECK_EQ(bytes[7], 0x42);

	void* refusedPinned = heap.AllocatePinned(16, 8);
	VHAL_CHECK(refusedPinned == nullptr);

	VHAL_CHECK_EQ(cells.takeCount - takesBefore, 3);
	VHAL_CHECK_EQ(CountingOom::notifyCount - notifiesBefore, 3);
	VHAL_CHECK_EQ(heap.UsedBlocks(), 1);
	VHAL_CHECK(!CountingOom::heldAtNotify);

	cells.refuse = false;
	Memory::Handle accepted = heap.Allocate(8);
	VHAL_CHECK(accepted.IsValid());
}


// A request for 0 bytes gets a valid handle of size 0, and the manager sees 1 byte in Take and in Give. Every other path passes the
// same size to Give as Take got, also after a Reallocate.
void ZeroSizeAndGiveSizesMatchTake() {
	ResetTracking();
	RecordingCellManager cells;
	TestHeap heap(cells);

	Memory::Handle empty = heap.Allocate(0);
	VHAL_CHECK(empty.IsValid());
	VHAL_CHECK_EQ(empty.Size(), 0);
	VHAL_CHECK_EQ(cells.lastTakeSize, 1);
	heap.Deallocate(empty);
	VHAL_CHECK_EQ(cells.lastGiveSize, 1);

	Memory::Handle sized = heap.Allocate(40);
	VHAL_CHECK_EQ(cells.lastTakeSize, 40);
	Memory::Handle grown = heap.Reallocate(sized, 100);
	VHAL_CHECK(grown.IsValid());
	VHAL_CHECK_EQ(cells.lastTakeSize, 100);
	VHAL_CHECK_EQ(cells.lastGiveSize, 40);
	heap.Deallocate(grown);
	VHAL_CHECK_EQ(cells.lastGiveSize, 100);

	void* pinned = heap.AllocatePinned(20, 8);
	VHAL_CHECK(pinned != nullptr);
	VHAL_CHECK_EQ(cells.lastTakeSize, 20);
	heap.ReleasePinned(pinned);
	VHAL_CHECK_EQ(cells.lastGiveSize, 20);

	void* pinnedEmpty = heap.AllocatePinned(0, 8);
	VHAL_CHECK(pinnedEmpty != nullptr);
	VHAL_CHECK_EQ(cells.lastTakeSize, 1);
	heap.ReleasePinned(pinnedEmpty);
	VHAL_CHECK_EQ(cells.lastGiveSize, 1);

	Memory::Handle fromEmptyHandle;
	Memory::Handle zeroGrown = heap.Reallocate(fromEmptyHandle, 0);
	VHAL_CHECK(zeroGrown.IsValid());
	VHAL_CHECK_EQ(zeroGrown.Size(), 0);
	VHAL_CHECK_EQ(cells.lastTakeSize, 1);
	heap.Deallocate(zeroGrown);
	VHAL_CHECK_EQ(cells.lastGiveSize, 1);
	VHAL_CHECK_EQ(TrackingLock::nestedCount, 0);
}


// Every case of Reallocate: smaller, equal, larger, refused, empty handle, stale handle and a handle of a Memory::Heap.
void ReallocateCoversEveryCase() {
	ResetTracking();
	RecordingCellManager cells;
	TestHeap heap(cells);

	{
		Memory::Handle block = heap.Allocate(64);
		void* before = block.Data();
		std::size_t takesBefore = cells.takeCount;

		Memory::Handle smaller = heap.Reallocate(block, 16);
		VHAL_CHECK(smaller.IsValid());
		VHAL_CHECK(smaller.Data() == before);
		VHAL_CHECK_EQ(smaller.Size(), 64);

		Memory::Handle equal = heap.Reallocate(block, 64);
		VHAL_CHECK(equal.Data() == before);
		VHAL_CHECK_EQ(equal.Size(), 64);
		VHAL_CHECK_EQ(cells.takeCount, takesBefore);
		heap.Deallocate(block);
	}

	{
		Memory::Handle block = heap.Allocate(64);
		std::uint8_t* bytes = static_cast<std::uint8_t*>(block.Data());
		std::memset(bytes, 0x5A, 64);
		Memory::Handle copy = block;
		std::size_t givesBefore = cells.giveCount;

		Memory::Handle grown = heap.Reallocate(block, 96);
		VHAL_CHECK(grown.IsValid());
		VHAL_CHECK_EQ(grown.Size(), 96);
		const std::uint8_t* moved = static_cast<const std::uint8_t*>(grown.Data());
		VHAL_CHECK_EQ(moved[0], 0x5A);
		VHAL_CHECK_EQ(moved[63], 0x5A);
		VHAL_CHECK(!block.IsValid());
		VHAL_CHECK(!copy.IsValid());
		VHAL_CHECK_EQ(cells.giveCount - givesBefore, 1);
		VHAL_CHECK_EQ(cells.lastGiveSize, 64);
		VHAL_CHECK_EQ(heap.UsedBlocks(), 1);
		heap.Deallocate(grown);
	}

	{
		Memory::Handle block = heap.Allocate(64);
		std::size_t notifiesBefore = CountingOom::notifyCount;
		cells.refuse = true;
		Memory::Handle refused = heap.Reallocate(block, 200);
		cells.refuse = false;
		VHAL_CHECK(!refused.IsValid());
		VHAL_CHECK(block.IsValid());
		VHAL_CHECK_EQ(block.Size(), 64);
		VHAL_CHECK_EQ(CountingOom::notifyCount - notifiesBefore, 1);
		heap.Deallocate(block);
	}

	{
		Memory::Handle empty;
		Memory::Handle fresh = heap.Reallocate(empty, 24);
		VHAL_CHECK(fresh.IsValid());
		VHAL_CHECK_EQ(fresh.Size(), 24);
		VHAL_CHECK(!empty.IsValid());
		heap.Deallocate(fresh);
	}

	{
		Memory::Handle block = heap.Allocate(8);
		Memory::Handle stale = block;
		heap.Deallocate(block);
		std::size_t givesBefore = cells.giveCount;

		Memory::Handle reused = heap.Allocate(8);
		VHAL_CHECK(reused.IsValid());
		Memory::Handle fresh = heap.Reallocate(stale, 16);
		VHAL_CHECK(fresh.IsValid());
		VHAL_CHECK_EQ(fresh.Size(), 16);
		VHAL_CHECK(fresh.Data() != reused.Data());
		VHAL_CHECK(!stale.IsValid());
		VHAL_CHECK(reused.IsValid());
		VHAL_CHECK_EQ(cells.giveCount - givesBefore, 0);
		heap.Deallocate(fresh);
		heap.Deallocate(reused);
	}

	{
		Memory::Heap<> plain(plainBuffer, sizeof(plainBuffer));
		Memory::Handle foreign = plain.Allocate(64);
		VHAL_CHECK(foreign.IsValid());
		std::memset(foreign.Data(), 0x33, 64);
		void* foreignData = foreign.Data();
		std::size_t givesBefore = cells.giveCount;

		Memory::Handle moved = heap.Reallocate(foreign, 96);
		VHAL_CHECK(moved.IsValid());
		VHAL_CHECK_EQ(moved.Size(), 96);
		VHAL_CHECK(moved.Data() != foreignData);
		VHAL_CHECK_EQ(static_cast<const std::uint8_t*>(moved.Data())[0], 0x33);
		VHAL_CHECK(foreign.IsValid());
		VHAL_CHECK(foreign.Data() == foreignData);
		VHAL_CHECK_EQ(cells.giveCount - givesBefore, 0);
		VHAL_CHECK_EQ(heap.UsedBlocks(), 1);
		heap.Deallocate(moved);
		plain.Deallocate(foreign);
	}

	{
		Memory::Heap<> plainHeap(plainBuffer, sizeof(plainBuffer));
		Memory::Handle foreign = plainHeap.Allocate(64);
		VHAL_CHECK(foreign.IsValid());
		void* foreignData = foreign.Data();
		std::size_t takesBefore = cells.takeCount;
		std::size_t givesBefore = cells.giveCount;
		std::size_t plainUsedBefore = plainHeap.UsedBytes();

		Memory::Handle plainSame = plainHeap.Reallocate(foreign, 16);
		VHAL_CHECK(plainSame.Data() == foreignData);

		Memory::Handle same = heap.Reallocate(foreign, 16);
		VHAL_CHECK(same.IsValid());
		VHAL_CHECK(same.Data() == foreignData);
		VHAL_CHECK_EQ(same.Size(), 64);
		VHAL_CHECK(foreign.IsValid());
		VHAL_CHECK(foreign.Data() == foreignData);
		VHAL_CHECK_EQ(cells.takeCount, takesBefore);
		VHAL_CHECK_EQ(cells.giveCount, givesBefore);
		VHAL_CHECK_EQ(heap.UsedBlocks(), 0);
		VHAL_CHECK_EQ(plainHeap.UsedBytes(), plainUsedBefore);
		plainHeap.Deallocate(foreign);
	}
	VHAL_CHECK_EQ(heap.UsedBlocks(), 0);
	VHAL_CHECK_EQ(cells.BusyCells(), 0);
	VHAL_CHECK_EQ(TrackingLock::nestedCount, 0);
}


// Every case of Deallocate: the handle is cleared, copies become invalid, a second call and a stale copy do nothing even when the
// entry is used again, and a handle of a Memory::Heap stays valid.
void DeallocateCoversEveryCase() {
	ResetTracking();
	RecordingCellManager cells;
	TestHeap heap(cells);

	Memory::Handle block = heap.Allocate(32);
	Memory::Handle copy = block;
	heap.Deallocate(block);
	VHAL_CHECK(!block.IsValid());
	VHAL_CHECK(!copy.IsValid());
	VHAL_CHECK_EQ(cells.giveCount, 1);
	VHAL_CHECK_EQ(cells.lastGiveSize, 32);
	VHAL_CHECK_EQ(heap.UsedBlocks(), 0);

	heap.Deallocate(block);
	VHAL_CHECK_EQ(cells.giveCount, 1);

	Memory::Handle reused = heap.Allocate(32);
	VHAL_CHECK(reused.IsValid());
	heap.Deallocate(copy);
	VHAL_CHECK(reused.IsValid());
	VHAL_CHECK_EQ(cells.giveCount, 1);
	VHAL_CHECK_EQ(heap.UsedBlocks(), 1);

	Memory::Handle emptyHandle;
	heap.Deallocate(emptyHandle);
	VHAL_CHECK_EQ(cells.giveCount, 1);

	Memory::Heap<> plain(plainBuffer, sizeof(plainBuffer));
	Memory::Handle foreign = plain.Allocate(32);
	VHAL_CHECK(foreign.IsValid());
	heap.Deallocate(foreign);
	VHAL_CHECK(foreign.IsValid());
	VHAL_CHECK_EQ(cells.giveCount, 1);
	VHAL_CHECK_EQ(heap.UsedBlocks(), 1);
	plain.Deallocate(foreign);

	heap.Deallocate(reused);
	VHAL_CHECK_EQ(heap.UsedBlocks(), 0);
	VHAL_CHECK_EQ(cells.BusyCells(), 0);
}


// A pinned block is aligned as asked and the manager sees the alignment. Alignments that are no power of two are refused before the
// manager and the out-of-memory policy are reached.
void PinnedBlocksAlignAndRefuseBadAlignments() {
	ResetTracking();
	RecordingCellManager cells;
	TestHeap heap(cells);

	void* block = heap.AllocatePinned(40, 16);
	VHAL_CHECK(block != nullptr);
	VHAL_CHECK(reinterpret_cast<std::uintptr_t>(block) % 16 == 0);
	VHAL_CHECK_EQ(cells.lastTakeAlignment, 16);
	VHAL_CHECK_EQ(cells.lastTakeSize, 40);

	std::size_t takesBefore = cells.takeCount;
	std::size_t notifiesBefore = CountingOom::notifyCount;
	VHAL_CHECK(heap.AllocatePinned(8, 0) == nullptr);
	VHAL_CHECK(heap.AllocatePinned(8, 3) == nullptr);
	VHAL_CHECK(heap.AllocatePinned(8, 24) == nullptr);
	VHAL_CHECK_EQ(cells.takeCount, takesBefore);
	VHAL_CHECK_EQ(CountingOom::notifyCount, notifiesBefore);

	heap.ReleasePinned(block);
	VHAL_CHECK_EQ(heap.UsedBlocks(), 0);
	VHAL_CHECK_EQ(cells.BusyCells(), 0);
}


// ReleasePinned ignores nullptr, a pointer inside a block, a foreign pointer, a handle block and a second release.
void ReleasePinnedIgnoresEverythingButItsBlock() {
	ResetTracking();
	RecordingCellManager cells;
	TestHeap heap(cells);

	void* block = heap.AllocatePinned(32, 8);
	VHAL_CHECK(block != nullptr);
	std::size_t givesBefore = cells.giveCount;

	heap.ReleasePinned(nullptr);
	heap.ReleasePinned(static_cast<std::uint8_t*>(block) + 1);
	int outside = 0;
	heap.ReleasePinned(&outside);
	VHAL_CHECK_EQ(cells.giveCount, givesBefore);
	VHAL_CHECK_EQ(heap.UsedBlocks(), 1);

	Memory::Handle handle = heap.Allocate(16);
	VHAL_CHECK(handle.IsValid());
	heap.ReleasePinned(handle.Data());
	VHAL_CHECK(handle.IsValid());
	VHAL_CHECK_EQ(cells.giveCount, givesBefore);
	VHAL_CHECK_EQ(heap.UsedBlocks(), 2);

	heap.ReleasePinned(block);
	VHAL_CHECK_EQ(cells.giveCount, givesBefore + 1);
	heap.ReleasePinned(block);
	VHAL_CHECK_EQ(cells.giveCount, givesBefore + 1);
	VHAL_CHECK_EQ(heap.UsedBlocks(), 1);
	heap.Deallocate(handle);
	VHAL_CHECK_EQ(heap.UsedBlocks(), 0);
}


// A pinned block takes an entry: with two entries, two pinned blocks leave no entry for a handle.
void PinnedBlockTakesAnEntry() {
	ResetTracking();
	RecordingCellManager cells;
	SmallHeap heap(cells);

	void* first = heap.AllocatePinned(8, 8);
	void* second = heap.AllocatePinned(8, 8);
	VHAL_CHECK(first != nullptr);
	VHAL_CHECK(second != nullptr);
	VHAL_CHECK_EQ(heap.UsedBlocks(), 2);

	std::size_t takesBefore = cells.takeCount;
	VHAL_CHECK(!heap.Allocate(8).IsValid());
	VHAL_CHECK_EQ(cells.takeCount, takesBefore);

	heap.ReleasePinned(first);
	VHAL_CHECK_EQ(heap.UsedBlocks(), 1);
	VHAL_CHECK(heap.Allocate(8).IsValid());
	heap.ReleasePinned(second);
}


// A handle whose entry is used again for a pinned block is not valid. Deallocate and Reallocate with that handle leave the pinned block
// alone: no block is given, and the pinned block is still there to be released.
void StaleHandleDoesNotReachPinnedBlock() {
	ResetTracking();
	RecordingCellManager cells;
	TestHeap heap(cells);

	Memory::Handle block = heap.Allocate(16);
	Memory::Handle stale = block;
	heap.Deallocate(block);

	void* pinned = heap.AllocatePinned(16, 8);
	VHAL_CHECK(pinned != nullptr);
	std::memset(pinned, 0x3C, 16);
	std::size_t takesBefore = cells.takeCount;
	std::size_t givesBefore = cells.giveCount;

	VHAL_CHECK(!stale.IsValid());
	VHAL_CHECK(stale.Data() == nullptr);
	heap.Deallocate(stale);
	VHAL_CHECK_EQ(cells.giveCount, givesBefore);

	Memory::Handle moved = heap.Reallocate(stale, 64);
	VHAL_CHECK(moved.IsValid());
	VHAL_CHECK(moved.Data() != pinned);
	VHAL_CHECK_EQ(cells.takeCount - takesBefore, 1);
	VHAL_CHECK_EQ(cells.giveCount, givesBefore);
	VHAL_CHECK_EQ(heap.UsedBlocks(), 2);

	const std::uint8_t* bytes = static_cast<const std::uint8_t*>(pinned);
	VHAL_CHECK_EQ(bytes[0], 0x3C);
	VHAL_CHECK_EQ(bytes[15], 0x3C);

	heap.ReleasePinned(pinned);
	VHAL_CHECK_EQ(cells.giveCount, givesBefore + 1);
	heap.Deallocate(moved);
	VHAL_CHECK_EQ(heap.UsedBlocks(), 0);
	VHAL_CHECK_EQ(cells.BusyCells(), 0);
	VHAL_CHECK_EQ(TrackingLock::nestedCount, 0);
}


// The pinned view of the heap: PinnedAllocatorOf gives the same behaviour through the interface's type.
void PinnedAllocatorOfServesManagedHeap() {
	ResetTracking();
	RecordingCellManager cells;
	TestHeap heap(cells);
	Memory::PinnedAllocatorOf<TestHeap> pinned(heap);
	Memory::IPinnedAllocator& view = pinned;

	void* block = view.AllocatePinned(24, 8);
	VHAL_CHECK(block != nullptr);
	VHAL_CHECK_EQ(heap.UsedBlocks(), 1);
	view.ReleasePinned(block);
	VHAL_CHECK_EQ(heap.UsedBlocks(), 0);
	VHAL_CHECK_EQ(cells.giveCount, 1);
}


// Every call that changes the heap takes the lock once, nothing is nested, and each manager call and notification sees the lock held.
void LockIsBalancedAndHeldInEveryManagerCall() {
	ResetTracking();
	RecordingCellManager cells;
	TestHeap heap(cells);

	Memory::Handle block = heap.Allocate(40);
	Memory::Handle grown = heap.Reallocate(block, 100);
	heap.Deallocate(grown);
	void* pinned = heap.AllocatePinned(16, 8);
	heap.ReleasePinned(pinned);
	cells.refuse = true;
	VHAL_CHECK(!heap.Allocate(8).IsValid());
	cells.refuse = false;

	VHAL_CHECK(TrackingLock::lockCount > 0);
	VHAL_CHECK_EQ(TrackingLock::lockCount, TrackingLock::unlockCount);
	VHAL_CHECK_EQ(TrackingLock::nestedCount, 0);
	VHAL_CHECK(!TrackingLock::held);
	VHAL_CHECK_EQ(cells.callsWithoutLock, 0);
	VHAL_CHECK(cells.callsWithLock > 0);
	VHAL_CHECK(!CountingOom::heldAtNotify);
}


// A static heap that another static object asks before the heap is constructed: the objects of a file are constructed in their order. The
// undefined-behaviour sanitizer ends the program at that call, since it finds the same mistake as IsConstructed, so a build with the
// sanitizers does not make it.
extern TestHeap lateHeap;

#ifdef __SANITIZE_ADDRESS__
static bool lateHeapConstructedEarly = false;
#else
static bool lateHeapConstructedEarly = lateHeap.IsConstructed();
#endif

static RecordingCellManager lateCells;
TestHeap lateHeap(lateCells);


// IsConstructed is false for a static heap whose constructor has not run, and true after it.
void IsConstructedTellsWhetherTheConstructorHasRun() {
	VHAL_CHECK(!lateHeapConstructedEarly);
	VHAL_CHECK(lateHeap.IsConstructed());
}


int main() {
	StringAndVectorOverFromHeapHoldValuesAndReturnBlocks();
	VectorAndSharedPtrOverTheHeapTypeHoldValues();
	FullTableRefusesWithoutAskingTheManager();
	RefusingManagerRefusesEveryPath();
	ZeroSizeAndGiveSizesMatchTake();
	ReallocateCoversEveryCase();
	DeallocateCoversEveryCase();
	PinnedBlocksAlignAndRefuseBadAlignments();
	ReleasePinnedIgnoresEverythingButItsBlock();
	PinnedBlockTakesAnEntry();
	StaleHandleDoesNotReachPinnedBlock();
	PinnedAllocatorOfServesManagedHeap();
	LockIsBalancedAndHeldInEveryManagerCall();
	IsConstructedTellsWhetherTheConstructorHasRun();

	return VhalCheck::Finish("TestManagedHeap");
}
