# Storage policies

Where a container keeps its elements. Header `Utilities/Memory/Storage.h`, namespace `Memory`.

A container takes a policy as its last template argument. The policy provides the memory; the container provides the operations.

| Policy | Where the memory is | Grows past the capacity |
|---|---|---|
| `Memory::Inside` | a member array of the container | no |
| `Memory::FromHeap<AllocatorType, Grow>` | a block of an allocator | when `Grow` is true |
| `Memory::PinnedFromHeap<heap>` | a pinned block of a static `Memory::Heap` or `Memory::ManagedHeap` | no |
| `Memory::External` | a span the caller gives | no |

`Inside` is the default. `FromHeap` is the heap policy of `Vector` and `String`; `PinnedFromHeap` is the heap policy of `RingBuffer`, `PacketQueue` and the VUB buffers, whose storage must never move. `External` serves both kinds of container.

## Two storages

A policy provides a storage for each way a container holds its elements:

```cpp
#include <Utilities/Memory/Storage.h>
#include <cstdint>
#include <span>

void Slots() {
	Memory::Inside::Storage<std::uint16_t, 4> slots;      // four constructed slots
	slots.Data()[0] = 1;
}
```

`Storage<ElementType, Capacity>` is for the slots of `RingBuffer`, `PacketQueue` and the VUB buffers. Every slot holds a constructed element from the start, and the container assigns into it.

```cpp
#include <Utilities/Memory/Storage.h>
#include <cstdint>

void Elements() {
	Memory::Inside::ContainerStorage<std::uint32_t, 4> elements;   // memory for four elements, none constructed
	elements.Data()[0] = 1;
}
```

`ContainerStorage<ElementType, Capacity>` is for the elements of `Vector` and `String`. Only the elements below the container's size are constructed, so the storage holds raw bytes aligned for `ElementType`; the container constructs and destroys each element with placement new and its destructor.

Both have `Ready()`, which is false when the storage has no memory, and `Data()`, which points to `Capacity` elements only while `Ready()` is true. A container refuses its writes while `Ready()` is false and holds no elements then.

## The container storage

| Member | Meaning |
|---|---|
| `Ready()` | the storage has its memory |
| `Data()` | the elements, or null when the storage has none |
| `Capacity()` | the elements the storage can hold now |
| `Reserve(newCapacity)` | true when the storage holds that many elements; false with its memory unchanged when it cannot |
| `CopyFor(wanted)` | an empty storage of the same kind with room for `wanted` elements, for a container copy |
| `Growth` | `false` for `Inside` and `External`, the `Grow` argument for `FromHeap` |

`Reserve` grows only a `FromHeap` storage: it reallocates the block from the allocator, which copies the elements to the new block. `Inside` and `External` have no allocator, so they never grow; a container refuses with `filled` before it asks.

## FromHeap

```cpp
#include <Utilities/Memory/Heap.h>
#include <Utilities/Memory/Storage.h>
#include <Utilities/Memory/Vector.h>
#include <cstdint>

alignas(8) uint8_t arena[256];
Memory::Heap<> heap{arena, sizeof(arena)};
Memory::AllocatorOf<Memory::Heap<>> allocator(heap);

void Fill() {
	Memory::FromHeap<>::ContainerStorage<int, 4> storage(&allocator);
	if (storage.Ready()) {
		storage.Data()[0] = 1;
	}

	Memory::Vector<int, 4, Memory::FromHeap<>> vector(&allocator);
	vector.PushBack(1);
}
```

- The allocator type is folded into the policy. `Memory::FromHeap<>` is `IAllocator`, which chooses the allocator at run time through a pointer. `Memory::FromHeap<Memory::Heap<>>` names a heap type: the container calls it directly, with no virtual table and no adapter. A heap type is any type with `Allocate`, `Deallocate` and `Reallocate`, such as `Memory::ManagedHeap`.
- The block is movable. The storage keeps a `Handle`, not a raw pointer, and `Data()` reads the current address from it, so a heap `Defragment()` may move the block under a container and the container keeps its elements.
- The allocator must outlive the storage. The storage gives the block back in its destructor.
- The block must be aligned for `ElementType`. The data of a movable heap block is 8-byte aligned, which covers every type up to 8 bytes of alignment. The storage checks the block it takes when it is constructed; an allocator that returns a block with a lower alignment leaves the storage not ready, and the container then refuses every write.
- `Grow` is an option of the policy, true by default. Growth needs an allocator and a block that can be replaced, and only a heap block has both; a growth policy of its own would have nothing to attach to for `Inside` and `External`, and an option lets a heap container keep a fixed capacity for a predictable time and memory.

## PinnedFromHeap

```cpp
#include <Utilities/Memory/Heap.h>
#include <Utilities/Memory/Storage.h>
#include <cstdint>

alignas(8) uint8_t arena[256];
Memory::Heap<> heap{arena, sizeof(arena)};

void Fill() {
	Memory::PinnedFromHeap<heap>::Storage<std::uint32_t, 8> block;
	block.Data()[0] = 1;
}
```

The heap is a static object with external linkage. It is a `Memory::Heap` or a `Memory::ManagedHeap`, any type with `AllocatePinned()`, `ReleasePinned()` and `IsConstructed()`; see [Heap manager](HeapManager.md). The storage gives its block back in its destructor, so the heap must be constructed before the storage and destroyed after it. A debug build asserts that the heap is constructed. The block never moves, so an interrupt or a DMA may keep the pointer; only `ReleasePinned` frees it. A `PinnedFromHeap` storage can be moved, not copied, and a move transfers the block. `PinnedFromHeap` has no container storage: a container whose block may not move takes `Inside` or `External`.

## External

```cpp
#include <Utilities/Memory/Storage.h>
#include <cstdint>
#include <span>

void Borrow() {
	std::uint8_t bytes[8] = {};
	Memory::External::Storage<std::uint8_t, 8> slots{std::span<std::uint8_t>(bytes)};
	slots.Data()[0] = 1;

	int values[4] = {};
	Memory::External::ContainerStorage<int, 4> elements{std::span<int>(values)};
	elements.Data()[0] = 1;
	(void)elements.Capacity();
}
```

The span must hold at least `Capacity` elements, or the storage is not ready. The caller keeps the memory for the life of the container and keeps it aligned for the element type.

## Refusals

A container reports a refused write with a status: `filled` for a fixed container that is full, `notReady` when the storage has no memory, and `outOfMemory` when the allocator refuses a larger block. No refusal crashes. The tests of the policies are in `Common/Utilities/Memory/.test/TestStorage.cpp`, `TestVectorStorage.cpp` and `TestStringStorage.cpp`.
