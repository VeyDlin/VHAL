#include <Utilities/Memory/Heap.h>
#include <Utilities/Memory/IAllocator.h>
#include <Utilities/Memory/IPinnedAllocator.h>
#include <Utilities/Memory/PoolAllocator.h>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include "SimCheck.h"


// Host tests of the pinned blocks: a heap's pinned blocks through PinnedAllocatorOf, and a pool's pinned blocks through
// IPinnedAllocator. A pinned block never moves, and it is freed only by ReleasePinned.


// A pinned block of each alignment has an address that is a multiple of the alignment.
void TestHeapBlocksAreAligned() {
	alignas(64) static uint8_t buffer[1024];
	Memory::Heap<> heap(buffer, sizeof(buffer));
	Memory::PinnedAllocatorOf<Memory::Heap<>> pinned(heap);

	const std::size_t alignments[3] = {8, 16, 32};
	for (std::size_t alignment : alignments) {
		void* block = pinned.AllocatePinned(40, alignment);
		SIM_CHECK(block != nullptr);
		SIM_CHECK(reinterpret_cast<std::uintptr_t>(block) % alignment == 0);
	}
}


// A movable block behind a pinned block moves down over a freed block, and the pinned block keeps its address and its bytes.
void TestHeapBlockSurvivesDefragment() {
	static uint8_t buffer[1024];
	Memory::Heap<Memory::IncrementalDefrag<8>> heap(buffer, sizeof(buffer));
	Memory::PinnedAllocatorOf<Memory::Heap<Memory::IncrementalDefrag<8>>> pinned(heap);

	void* pinnedBlock = pinned.AllocatePinned(64, 8);
	SIM_CHECK(pinnedBlock != nullptr);
	std::memset(pinnedBlock, 0x5A, 64);

	Memory::Handle freed = heap.Allocate(64);
	Memory::Handle movable = heap.Allocate(64);
	SIM_CHECK(freed.IsValid());
	SIM_CHECK(movable.IsValid());
	std::memset(movable.Data(), 0x3C, 64);
	void* movableBefore = movable.Data();

	heap.Deallocate(freed);
	heap.Defragment();

	SIM_CHECK(movable.Data() != movableBefore);
	SIM_CHECK(static_cast<uint8_t*>(pinnedBlock)[0] == 0x5A);
	SIM_CHECK(static_cast<uint8_t*>(pinnedBlock)[63] == 0x5A);
	SIM_CHECK(static_cast<uint8_t*>(movable.Data())[0] == 0x3C);
	SIM_CHECK(static_cast<uint8_t*>(movable.Data())[63] == 0x3C);
}


// Releasing a pinned block gives its bytes back, so a request of the same size at the same place succeeds again.
void TestReleaseGivesTheMemoryBack() {
	static uint8_t buffer[512];
	Memory::Heap<> heap(buffer, sizeof(buffer));
	Memory::PinnedAllocatorOf<Memory::Heap<>> pinned(heap);

	void* first = pinned.AllocatePinned(400, 8);
	SIM_CHECK(first != nullptr);
	SIM_CHECK(pinned.AllocatePinned(400, 8) == nullptr);

	pinned.ReleasePinned(first);
	void* again = pinned.AllocatePinned(400, 8);
	SIM_CHECK(again != nullptr);
	SIM_CHECK(again == first);
}


// A pool serves a pinned block from its free list. The block is not handed out again by the handle path, and it is
// counted as allocated until ReleasePinned gives it back.
void TestPoolServesPinnedBlocks() {
	Memory::PoolAllocator<32, 2, true> pool;
	Memory::IPinnedAllocator& pinned = pool;
	Memory::IAllocator& allocator = pool;

	void* block = pinned.AllocatePinned(32, 8);
	SIM_CHECK(block != nullptr);
	SIM_CHECK(reinterpret_cast<std::uintptr_t>(block) % 8 == 0);
	SIM_CHECK(pool.FreeCount() == 1);

	Memory::Handle handle = allocator.Allocate(32);
	SIM_CHECK(handle.IsValid());
	SIM_CHECK(handle.Data() != block);
	SIM_CHECK(pool.FreeCount() == 0);
	SIM_CHECK(!allocator.Allocate(1).IsValid());
	SIM_CHECK(pinned.AllocatePinned(8, 8) == nullptr);

	pinned.ReleasePinned(block);
	SIM_CHECK(pool.FreeCount() == 1);
	Memory::Handle again = allocator.Allocate(8);
	SIM_CHECK(again.IsValid());
}


// A request above the block size, or with an alignment that is not a power of two, is refused without taking a block.
// An alignment that the block's address does not have is refused too, so a returned block is always aligned.
void TestPoolRefusesSizeAndAlignment() {
	Memory::PoolAllocator<32, 2, true> pool;
	Memory::IPinnedAllocator& pinned = pool;

	SIM_CHECK(pinned.AllocatePinned(33, 8) == nullptr);
	SIM_CHECK(pinned.AllocatePinned(8, 3) == nullptr);
	SIM_CHECK(pinned.AllocatePinned(8, 0) == nullptr);
	SIM_CHECK(pool.FreeCount() == 2);

	const std::size_t alignments[4] = {16, 32, 64, 1U << 30};
	for (std::size_t alignment : alignments) {
		void* block = pinned.AllocatePinned(8, alignment);
		SIM_CHECK(block == nullptr || reinterpret_cast<std::uintptr_t>(block) % alignment == 0);
		if (block != nullptr) {
			pinned.ReleasePinned(block);
		}
	}
	SIM_CHECK(pool.FreeCount() == 2);

	SIM_CHECK(pinned.AllocatePinned(32, 8) != nullptr);
}


// ReleasePinned ignores a pointer inside a block, a pointer outside the pool, a pointer to a block that the handle path
// holds, nullptr, and the same pinned block a second time. The free list is not changed by any of them.
void TestPoolIgnoresForeignPointers() {
	Memory::PoolAllocator<32, 2, true> pool;
	Memory::IPinnedAllocator& pinned = pool;
	Memory::IAllocator& allocator = pool;

	void* block = pinned.AllocatePinned(32, 8);
	SIM_CHECK(block != nullptr);
	SIM_CHECK(pool.FreeCount() == 1);

	pinned.ReleasePinned(static_cast<uint8_t*>(block) + 1);
	SIM_CHECK(pool.FreeCount() == 1);

	int outside = 0;
	pinned.ReleasePinned(&outside);
	SIM_CHECK(pool.FreeCount() == 1);

	pinned.ReleasePinned(nullptr);
	SIM_CHECK(pool.FreeCount() == 1);

	Memory::Handle handle = allocator.Allocate(32);
	SIM_CHECK(handle.IsValid());
	pinned.ReleasePinned(handle.Data());
	SIM_CHECK(pool.FreeCount() == 0);
	SIM_CHECK(handle.IsValid());

	pinned.ReleasePinned(block);
	SIM_CHECK(pool.FreeCount() == 1);
	pinned.ReleasePinned(block);
	SIM_CHECK(pool.FreeCount() == 1);

	Memory::Handle second = allocator.Allocate(32);
	SIM_CHECK(second.IsValid());
	SIM_CHECK(second.Data() != handle.Data());
	SIM_CHECK(!allocator.Allocate(32).IsValid());
}


int main() {
	TestHeapBlocksAreAligned();
	TestHeapBlockSurvivesDefragment();
	TestReleaseGivesTheMemoryBack();
	TestPoolServesPinnedBlocks();
	TestPoolRefusesSizeAndAlignment();
	TestPoolIgnoresForeignPointers();

	return MemorySim::Finish("TestPinnedAllocator");
}
