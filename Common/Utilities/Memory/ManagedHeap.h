#pragma once

#include <Utilities/Memory/Handle.h>
#include <Utilities/Memory/HeapManager.h>
#include <Utilities/Memory/HeapPolicies.h>
#include <Utilities/Memory/IAllocator.h>
#include <System/System.h>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace Memory {


// A heap that serves every container, over a manager that the user writes (the concept is HeapManager, in HeapManager.h). The heap
// keeps a table of BlockCount entries, one for each block in use, so at most BlockCount blocks are in use at a time: a request
// when the table is full is refused, even when the manager has memory left. The blocks are the manager's: the heap asks the
// manager for each block with Take() and gives it back with Give().
//
// What the user keeps:
// - The manager outlives the heap. The heap outlives every container and every pinned block that it serves, because their
//   destructors give the blocks back to it. A block given back after the heap is destroyed is a use after free.
// - Blocks do not move. There is no defragmentation: a block stays at the address that Take() gave it until Give(). A manager that
//   fragments its memory refuses requests that a moving heap would meet.
// - A call from an interrupt is possible when the manager and the lock policy allow it. The heap does not check this. With NoLock,
//   the manager must itself be safe to call from an interrupt; a lock policy that disables interrupts makes every call safe when the
//   manager is.
//
// What the heap does:
// - A request for 0 bytes gives a valid handle of size 0. The manager gets 1 byte in Take() and in Give().
// - Handle blocks are aligned to 8 bytes, as in Memory::Heap. A pinned block is aligned as asked.
// - A request that is refused, because the table is full or the manager has no such block, calls OomPolicy::Notify() after the lock
//   is released. An alignment that is not a power of two is refused without a call to the manager and without OomPolicy.
// - A debug build asserts that a block of the manager has the alignment that was asked.
// - Each public call that changes the heap takes the lock once. Take(), Give() and the copy of Reallocate() run under it.
//
// Example:
//
//     class CellHeap {
//     public:
//         void* Take(std::size_t size, std::size_t alignment);
//         void Give(void* data, std::size_t size);
//     };
//
//     CellHeap cells;
//     Memory::ManagedHeap<CellHeap, 16> heap(cells);
//     Memory::String<16, Memory::FromHeap<>> text("hello", &heap);
template <HeapManager ManagerType, std::size_t BlockCount, typename LockPolicy = NoLock, typename OomPolicy = NoOom>
class ManagedHeap final : public IAllocator {
	static_assert(BlockCount > 0, "a managed heap needs at least one block");

private:
	static constexpr std::size_t kHandleAlignment = 8;


	ManagerType* manager = nullptr;


	// The entry table. An entry is free when data is null. A handle block has alive set, and its handles match it by generation. A
	// pinned block has data set and alive clear, so no handle can match it, and ReleasePinned finds it by its data pointer.
	// ReleasePinned ignores nullptr, a pointer that no entry holds, a pointer to a handle block and a second release of a block.
	Entry entries[BlockCount];


public:
	explicit ManagedHeap(ManagerType& heapManager)
		: manager(&heapManager) {
	}


	// Non-copyable
	ManagedHeap(const ManagedHeap&) = delete;
	ManagedHeap& operator=(const ManagedHeap&) = delete;


	// Returns an invalid handle, and calls OomPolicy::Notify(), when the table is full or the manager refuses the block.
	Handle Allocate(std::size_t size) override {
		LockPolicy::Lock();
		Handle result = AllocateLocked(size);
		LockPolicy::Unlock();

		if (!result.IsValid()) {
			OomPolicy::Notify();
		}
		return result;
	}


	// Gives the block back and clears handle. Other copies of the handle become invalid. A handle that this heap does not hold, a
	// stale handle and an empty handle are left as they are.
	void Deallocate(Handle& handle) override {
		LockPolicy::Lock();
		DeallocateLocked(handle);
		LockPolicy::Unlock();
	}


	// Returns a block of newSize bytes with the data of handle. A smaller or equal size returns the same handle. A larger size takes a
	// new block, copies the data, gives the old block back and clears handle, so the old copies become invalid. A handle that this heap
	// does not hold is left to its owner, and its data is copied into the new block. When the new block is refused, the result is
	// invalid and handle keeps its block and its bytes.
	Handle Reallocate(Handle& handle, std::size_t newSize) override {
		LockPolicy::Lock();
		Handle result = ReallocateLocked(handle, newSize);
		LockPolicy::Unlock();

		if (!result.IsValid()) {
			OomPolicy::Notify();
		}
		return result;
	}


	// Returns the data of a pinned block of size bytes, aligned to alignment, or nullptr when the table is full or the manager refuses
	// the block. The alignment must be a power of two; any other alignment is refused without a call to the manager. The block stays
	// until ReleasePinned() gives it back.
	void* AllocatePinned(std::size_t size, std::size_t alignment) {
		if (!IsPowerOfTwo(alignment)) {
			return nullptr;
		}

		LockPolicy::Lock();
		void* block = AllocatePinnedLocked(size, alignment);
		LockPolicy::Unlock();

		if (block == nullptr) {
			OomPolicy::Notify();
		}
		return block;
	}


	// Gives a block of AllocatePinned() back. nullptr and any pointer that is not a pinned block are ignored.
	void ReleasePinned(void* data) {
		LockPolicy::Lock();
		Entry* entry = FindPinnedEntry(data);
		if (entry != nullptr) {
			manager->Give(entry->data, ManagerSize(entry->size));
			entry->Deactivate();
		}
		LockPolicy::Unlock();
	}


	// The number of entries in use: the handle blocks and the pinned blocks.
	std::size_t UsedBlocks() const {
		std::size_t used = 0;
		for (std::size_t index = 0; index < BlockCount; ++index) {
			if (entries[index].data != nullptr) {
				used++;
			}
		}
		return used;
	}


	// False only for an object whose constructor has not run, such as a static object seen by another unit before its initialisation.
	bool IsConstructed() const {
		return manager != nullptr;
	}


private:
	static std::size_t ManagerSize(std::size_t size) {
		return size == 0 ? 1 : size;
	}


	static bool IsPowerOfTwo(std::size_t value) {
		return value != 0 && (value & (value - 1)) == 0;
	}


	// True when entry is one of the slots of this table. The check is made on the addresses, so an entry of another heap or of a pool
	// is refused before its content is read.
	bool InEntryTable(const Entry* entry) const {
		std::uintptr_t start = reinterpret_cast<std::uintptr_t>(entries);
		std::uintptr_t address = reinterpret_cast<std::uintptr_t>(entry);
		std::uintptr_t offset = address - start;
		return offset < sizeof(entries) && offset % sizeof(Entry) == 0;
	}


	// The first free slot, or nullptr when the table is full. Checked before the manager is asked.
	Entry* FindFreeEntry() {
		for (std::size_t index = 0; index < BlockCount; ++index) {
			if (entries[index].data == nullptr) {
				return &entries[index];
			}
		}
		return nullptr;
	}


	// The pinned slot that holds data, or nullptr. A handle block is never a match, because it is alive.
	Entry* FindPinnedEntry(const void* data) {
		if (data == nullptr) {
			return nullptr;
		}

		for (std::size_t index = 0; index < BlockCount; ++index) {
			if (entries[index].data == data && !entries[index].alive) {
				return &entries[index];
			}
		}
		return nullptr;
	}


	// Asks the manager for a block. Returns nullptr when the manager refuses it.
	void* TakeBlock(std::size_t size, std::size_t alignment) {
		void* block = manager->Take(ManagerSize(size), alignment);
#ifndef NDEBUG
		if (block != nullptr) {
			bool aligned = reinterpret_cast<std::uintptr_t>(block) % alignment == 0;
			SystemAssert(aligned, "HeapManager::Take returned a block that is not aligned as asked");
		}
#endif
		return block;
	}


	// The caller holds the lock. Returns an invalid handle when the table is full or the manager refuses the block.
	Handle AllocateLocked(std::size_t size) {
		Entry* entry = FindFreeEntry();
		if (entry == nullptr) {
			return Handle();
		}

		void* block = TakeBlock(size, kHandleAlignment);
		if (block == nullptr) {
			return Handle();
		}

		entry->Activate(block, size);
		return Handle(entry);
	}


	// The caller holds the lock. A pinned block takes a free slot and keeps it with data set and alive clear.
	void* AllocatePinnedLocked(std::size_t size, std::size_t alignment) {
		Entry* entry = FindFreeEntry();
		if (entry == nullptr) {
			return nullptr;
		}

		void* block = TakeBlock(size, alignment);
		if (block == nullptr) {
			return nullptr;
		}

		entry->data = block;
		entry->size = size;
		return block;
	}


	// The caller holds the lock. Gives the block of handle back and clears handle. A handle that this heap does not hold, a stale handle
	// and an empty handle are left as they are.
	void DeallocateLocked(Handle& handle) {
		Entry* entry = handle.GetEntry();
		if (entry == nullptr || !InEntryTable(entry)) {
			return;
		}

		manager->Give(entry->data, ManagerSize(entry->size));
		entry->Deactivate();
		handle = Handle();
	}


	// The caller holds the lock. See Reallocate().
	Handle ReallocateLocked(Handle& handle, std::size_t newSize) {
		Entry* entry = handle.GetEntry();
		if (entry == nullptr) {
			return AllocateLocked(newSize);
		}

		bool ours = InEntryTable(entry);
		if (ours && newSize <= entry->size) {
			return handle;
		}

		std::size_t oldSize = handle.Size();
		Handle fresh = AllocateLocked(newSize);
		if (!fresh.IsValid()) {
			return Handle();
		}

		std::size_t copySize = oldSize < newSize ? oldSize : newSize;
		std::memcpy(fresh.Data(), handle.Data(), copySize);
		if (ours) {
			DeallocateLocked(handle);
		}
		return fresh;
	}
};


}
