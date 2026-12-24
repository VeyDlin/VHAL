# Heap manager

A heap manager is a class with two functions: `Take` gives a block of memory, and `Give` takes it back. `Memory::ManagedHeap` makes a heap of it, and that heap serves the containers that take a heap: `String`, `Vector`, `SharedPtr`, `RingBuffer`, `PacketQueue`, the VUB buffers and the network clients. The manager decides where a block goes; the heap keeps the handles, the lock and the out-of-memory policy.

Header `Utilities/Memory/ManagedHeap.h`, namespace `Memory`. The concept that the manager meets is in `Utilities/Memory/HeapManager.h`.

| Choice | Blocks move | Sizes | Who writes the algorithm |
|---|---|---|---|
| `Memory::Heap` | yes, when a defragmentation policy runs | any size that fits the buffer | the library |
| `Memory::PoolAllocator` | no | one block size | the library |
| `Memory::ManagedHeap` over an own manager | no | any size that the manager accepts | the user, in `Take` and `Give` |

Use `Memory::Heap` when the library's first fit with defragmentation is enough. Use `PoolAllocator` when every block has the same size. Write an own manager when the memory has a shape that the library does not know, such as a fixed arena, a region of RAM or a C allocator, or when the placement must be a particular one.

## Example

The example manager keeps 32 cells of 32 bytes. A bit map marks the free cells. The page's test compiles the same class, and `CheckHeapManager` accepts it.

```cpp
#include <Utilities/Memory/ManagedHeap.h>
#include <Utilities/Memory/String.h>
#include <Utilities/Memory/Vector.h>
#include <cstddef>
#include <cstdint>
#include <cstdio>

// A manager of 32 cells of 32 bytes. A bit map marks the free cells: a set bit is a free cell. A block is a run of cells, so every
// block starts at a cell and is aligned to 32.
class ExampleCellHeap {
private:
	static constexpr std::size_t cellSize = 32U;
	static constexpr std::size_t cellCount = 32U;

	alignas(cellSize) std::uint8_t storage[cellSize * cellCount] = {};
	std::uint32_t freeCells = 0xFFFFFFFFU;


public:
	void* Take(std::size_t size, std::size_t alignment) {
		if (alignment > cellSize || size > cellSize * cellCount) {
			return nullptr;
		}

		std::size_t cells = (size + cellSize - 1U) / cellSize;
		std::size_t run = 0U;
		for (std::size_t cell = 0U; cell < cellCount; cell++) {
			run = ((freeCells >> cell) & 1U) != 0U ? run + 1U : 0U;
			if (run == cells) {
				std::size_t first = cell + 1U - cells;
				for (std::size_t mark = first; mark <= cell; mark++) {
					freeCells &= ~(1U << mark);
				}

				return &storage[first * cellSize];
			}
		}

		return nullptr;
	}


	void Give(void* data, std::size_t size) {
		std::size_t first = static_cast<std::size_t>(static_cast<std::uint8_t*>(data) - storage) / cellSize;
		std::size_t cells = (size + cellSize - 1U) / cellSize;
		for (std::size_t mark = first; mark < first + cells; mark++) {
			freeCells |= 1U << mark;
		}
	}
};

void UseExampleCellHeap() {
	ExampleCellHeap cells;
	Memory::ManagedHeap<ExampleCellHeap, 16> heap(cells);

	Memory::String<16, Memory::FromHeap<>> text("hello", &heap);
	Memory::Vector<int, 4, Memory::FromHeap<>> values(&heap);
	for (int index = 0; index < 10; index++) {
		values.PushBack(index * index);
	}

	std::printf("%s, %u values, the last one is %d\n", text.Data(), static_cast<unsigned int>(values.Size()), values[values.Size() - 1]);
}
```

What the example relies on:
- `Take` refuses a size above 1024 bytes before it rounds the size up, so the rounding cannot wrap around.
- The storage is aligned to 32 and every block starts at a cell. Every alignment up to 32 is met, and a larger one is refused.
- The bit map is outside the cells. `Give` only sets bits, so the bytes of a block in use are never touched.
- `Give` gets the same size as `Take`, so it frees the same cells.

`String` and `Vector` take `&heap`, which converts to `IAllocator*`. The String holds its text in one block, and the Vector grows past its four elements by taking a larger block before it gives back the old one.

## The contract of a manager

`Take(size, alignment)` returns the address of `size` bytes aligned to `alignment`, or `nullptr`. `Give(data, size)` takes back a block with the size that `Take` got.

| Rule | What goes wrong when it is broken |
|---|---|
| `Take` returns an address that is aligned to `alignment`, or `nullptr`. | A debug build asserts in `ManagedHeap`. A release build hands a misaligned block to the container, which faults on some cores. |
| `Take` may refuse any request. | Nothing is wrong: the heap reports the refusal and calls `OomPolicy::Notify()`. |
| `Take` never gives a block with a smaller alignment than asked. | The container gets a misaligned block, as above. |
| `size` is never 0 in `Take` or in `Give`. The heap passes 1 for a request of 0 bytes. | A zero-byte block can share its address with the next block. |
| A size near the top of `std::size_t` is refused. The arithmetic does not wrap around. | The rounding wraps, the manager gives a block that is smaller than asked, and the container writes past its end. `CheckHeapManager` reports `impossibleSize`. |
| A block stays at its address, and the manager does not touch its bytes, from `Take` to `Give`. | The bytes of a block in use change, for example when a free-list link is written into a block. `CheckHeapManager` reports `dataChanged`. |
| `Give` gets the size that `Take` got, and frees exactly the cells or bytes of that block. | Another block that is in use is given back, or memory is lost. `CheckHeapManager` reports `overlapping` or `memoryLost`. |
| When every block is given back, the manager can give the same blocks again. | Memory leaks in the manager: later requests are refused although the program holds nothing. `CheckHeapManager` reports `memoryLost`. |
| The manager has no lock of its own. `ManagedHeap` calls it under its lock policy. | With `NoLock`, two tasks that use the heap change the bit map at the same time. |

The heap never gives a block that it did not take, so `Give` does not need to check its pointer.

## ManagedHeap

```cpp
#include <Utilities/Memory/ManagedHeap.h>
#include <cstddef>

class OneBlockManager {
public:
	void* Take(std::size_t, std::size_t) {
		return nullptr;
	}


	void Give(void*, std::size_t) {
	}
};

void Declare() {
	OneBlockManager manager;
	Memory::ManagedHeap<OneBlockManager, 4> heap(manager);
	Memory::Handle block = heap.Allocate(16);
	heap.Deallocate(block);
}
```

`template <HeapManager ManagerType, std::size_t BlockCount, typename LockPolicy = NoLock, typename OomPolicy = NoOom> class ManagedHeap`:

| Parameter | Meaning |
|---|---|
| `ManagerType` | the manager, a class that meets `HeapManager` |
| `BlockCount` | the number of entries: the blocks in use at a time, handle blocks and pinned blocks together |
| `LockPolicy` | the lock; `NoLock` has no code. A policy has `static void Lock()` and `static void Unlock()`. |
| `OomPolicy` | the out-of-memory policy; `NoOom` does nothing, `OomHandler<&Function>` calls `Function()` |

`ManagedHeap` derives from `IAllocator`, so `Memory::FromHeap<>` takes it through a pointer. `Memory::FromHeap<ManagedHeapType>` calls it directly.

| Function | Result |
|---|---|
| `ManagedHeap(ManagerType& manager)` | a heap over the manager. The manager outlives the heap. |
| `Allocate(size)` | a handle. Invalid when the table is full or the manager refuses. |
| `Deallocate(handle)` | gives the block back and clears `handle`. A handle of another allocator, a stale handle and an empty handle are left as they are. |
| `Reallocate(handle, newSize)` | a handle of `newSize` bytes with the data of `handle`. |
| `AllocatePinned(size, alignment)` | the address of a block that never moves, or `nullptr`. The alignment must be a power of two. |
| `ReleasePinned(data)` | gives a pinned block back. Other pointers are ignored. |
| `UsedBlocks()` | the entries in use, handle blocks and pinned blocks |
| `IsConstructed()` | false only for an object whose constructor has not run |

Rules:
- A request for 0 bytes gives a valid handle with `Size()` 0. The manager sees 1 byte in `Take` and in `Give`.
- A handle block is aligned to 8 bytes, as in `Memory::Heap`. The manager gets the alignment 8 in `Take`. A pinned block gets the alignment that was asked.
- A full table and a refusing manager both return an invalid handle and call `OomPolicy::Notify()`, after the lock is released. `UsedBlocks()` tells them apart: a full table has `UsedBlocks()` equal to `BlockCount`.
- Use `UsedBlocks()` to choose `BlockCount`. Run the program with a large table, read `UsedBlocks()` at the points where the program holds the most blocks, and take that value. A smaller table refuses requests that the manager could serve.
- A block never moves. There is no defragmentation, and `Data()` stays valid until the block is freed or grows.
- Growth needs the old block and the new block at the same time. `Reallocate` takes the new block, copies the data, and then gives the old block back. If the manager refuses the new block, the handle keeps its block and its data.
- `ManagedHeap` has no assertion about interrupts. Whether an interrupt may call it depends on the lock policy and on the manager. See [The lock](#the-lock).
- `ManagedHeap` is not copyable. The manager and the heap must outlive every container and every pinned block that they serve.

## Pinned blocks

A pinned block is a block that never moves and that is given back with `ReleasePinned`. `RingBuffer` takes one through `Memory::PinnedFromHeap<heap>`, where `heap` is a static object. The heap has to be constructed before the ring, so the manager is a static object too, declared before the heap.

```cpp
#include <Utilities/Buffer/RingBuffer.h>
#include <Utilities/Memory/IPinnedAllocator.h>
#include <Utilities/Memory/ManagedHeap.h>
#include <Utilities/Memory/Storage.h>
#include <cstddef>
#include <cstdint>

// A manager of 32 cells of 32 bytes. A bit map marks the free cells: a set bit is a free cell. A block is a run of cells, so every
// block starts at a cell and is aligned to 32.
class ExampleCellHeap {
private:
	static constexpr std::size_t cellSize = 32U;
	static constexpr std::size_t cellCount = 32U;

	alignas(cellSize) std::uint8_t storage[cellSize * cellCount] = {};
	std::uint32_t freeCells = 0xFFFFFFFFU;


public:
	void* Take(std::size_t size, std::size_t alignment) {
		if (alignment > cellSize || size > cellSize * cellCount) {
			return nullptr;
		}

		std::size_t cells = (size + cellSize - 1U) / cellSize;
		std::size_t run = 0U;
		for (std::size_t cell = 0U; cell < cellCount; cell++) {
			run = ((freeCells >> cell) & 1U) != 0U ? run + 1U : 0U;
			if (run == cells) {
				std::size_t first = cell + 1U - cells;
				for (std::size_t mark = first; mark <= cell; mark++) {
					freeCells &= ~(1U << mark);
				}

				return &storage[first * cellSize];
			}
		}

		return nullptr;
	}


	void Give(void* data, std::size_t size) {
		std::size_t first = static_cast<std::size_t>(static_cast<std::uint8_t*>(data) - storage) / cellSize;
		std::size_t cells = (size + cellSize - 1U) / cellSize;
		for (std::size_t mark = first; mark < first + cells; mark++) {
			freeCells |= 1U << mark;
		}
	}
};


using PoolHeap = Memory::ManagedHeap<ExampleCellHeap, 4>;

ExampleCellHeap cells;                                  // the manager first: the heap keeps a pointer to it
PoolHeap heap(cells);
RingBuffer<std::uint8_t, 64, Memory::PinnedFromHeap<heap>> ring;
Memory::PinnedAllocatorOf<PoolHeap> pinned(heap);       // the same heap as IPinnedAllocator

void UsePinned() {
	std::uint8_t sample = 7;
	ring.Push(sample);
	void* block = pinned.AllocatePinned(16, 8);
	pinned.ReleasePinned(block);
}
```

- `PinnedFromHeap<heap>` takes the block when the ring is constructed and gives it back when the ring is destroyed. A debug build asserts that the heap is constructed.
- `PinnedAllocatorOf<PoolHeap>` gives the `IPinnedAllocator` view of the heap. It forwards to `AllocatePinned` and `ReleasePinned`.
- A pinned block takes one entry of the table, so a ring and a pinned allocation count against `BlockCount`.

## The lock

`NoLock` is right when one context uses the heap. A heap that several tasks use needs a lock policy. A heap that an interrupt uses needs a policy that disables the interrupts, and a manager whose `Take` and `Give` are short enough to run with the interrupts off. `ManagedHeap` does not check either rule.

`System::CriticalSection(true)` enters a section and `System::CriticalSection(false)` leaves it. The sections nest. The policy below uses them:

```cpp
#include <Utilities/Memory/ManagedHeap.h>
#include <System/System.h>
#include <cstddef>

// The lock of a heap that tasks and interrupts share. Each call of the heap runs with the interrupts masked.
struct CriticalLock {
	static void Lock() {
		System::CriticalSection(true);
	}


	static void Unlock() {
		System::CriticalSection(false);
	}
};

template <typename ManagerType>
void UseLockedHeap(ManagerType& cells) {
	Memory::ManagedHeap<ManagerType, 16, CriticalLock> heap(cells);
	Memory::Handle block = heap.Allocate(32);
	heap.Deallocate(block);
}
```

Keep the manager's `Take` and `Give` short. They run with the interrupts masked.

## An existing allocator as a manager

A C allocator can be the manager. This one wraps `malloc` and `free`. `malloc` takes no alignment argument, and it gives blocks aligned for `alignof(std::max_align_t)` only, so the manager refuses every larger alignment.

```cpp
#include <Utilities/Memory/ManagedHeap.h>
#include <cstddef>
#include <cstdlib>

class MallocManager {
public:
	void* Take(std::size_t size, std::size_t alignment) {
		if (alignment > alignof(std::max_align_t)) {
			return nullptr;
		}

		return std::malloc(size);
	}


	void Give(void* data, std::size_t) {
		std::free(data);
	}
};

void UseMalloc() {
	MallocManager manager;
	Memory::ManagedHeap<MallocManager, 8> heap(manager);
	Memory::Handle block = heap.Allocate(40);
	heap.Deallocate(block);
}
```

What to watch for:
- An allocator without an alignment argument must refuse every alignment above the one it guarantees. Refusing is allowed; a misaligned block is not.
- An allocator with an alignment argument, such as `aligned_alloc`, needs the size rounded up to a multiple of the alignment. The rounding must not wrap around, so the manager refuses a size above `max - alignment` before it adds.
- `Give` gets only the pointers and sizes that `Take` returned. `free` ignores the size, so the manager needs no record of it.

## Checking an own manager

`Memory::CheckHeapManager` checks a manager against the contract above. It takes and gives blocks through the manager, and it returns the first rule that the manager breaks. It does not allocate memory itself and it prints nothing.

```cpp
#include <Utilities/Memory/HeapManagerCheck.h>

template <typename ManagerType>
bool ManagerIsCorrect(ManagerType& manager) {
	return Memory::CheckHeapManager(manager) == Memory::HeapManagerFault::none;
}
```

The check runs in a test on the PC. On the device, run it once at start-up in a debug build, so that a broken manager stops the program before it corrupts data:

```cpp
#include <System/System.h>
#include <Utilities/Memory/HeapManagerCheck.h>

template <typename ManagerType>
void CheckOnDevice(ManagerType& manager) {
#ifndef NDEBUG
	Memory::HeapManagerFault fault = Memory::CheckHeapManager(manager);
	SystemAssert(fault == Memory::HeapManagerFault::none, "the heap manager breaks its contract");
#else
	(void)manager;
#endif
}
```

Arguments: `CheckHeapManager<BlockCount = 16>(manager, largestBytes = 64, steps = 2000)`.
- `BlockCount` is the number of blocks that the check holds at a time. Each block costs one slot of the check: 12 bytes on a 32-bit CPU and 24 bytes on a 64-bit host.
- `largestBytes` is the largest block that a random step asks for. Choose it so that `BlockCount` times `largestBytes` is near the free memory of the manager, so that refusals happen too.
- `steps` is the number of random steps. The seed is fixed, so a run gives the same result on every host.

The stack: the check keeps its slots on the stack. `HeapManagerCheck.h` gives the figures for a Cortex-M4 at `-Os` with GCC 15.2: about 310 bytes of stack for the default of 16 slots, and about 945 bytes of text for the check with a small cell manager.

| Fault | The rule that is broken | The usual mistake |
|---|---|---|
| `noMemory` | With every block free, a block of one byte aligned to 8 is refused. | The manager refuses a request it could serve, for example because its alignment or cell count check is one too strict. |
| `notAligned` | A block has a smaller alignment than asked. | The alignment argument is ignored. |
| `impossibleSize` | A size near the top of `std::size_t` gets a block. | The size arithmetic wraps around, so a small block comes back. |
| `overlapping` | A new block shares bytes with a block in use. | The size is rounded down, so the block is shorter than the cells it needs, and the next block starts inside it. |
| `dataChanged` | The bytes of a block in use have changed. | `Take` clears one cell more than the block, or `Give` writes a link behind the block. |
| `memoryLost` | With every block given back, the manager has less free memory than at the start. | `Give` frees only the first cell of a block. |

The check returns `none` for the example of this page, for the cell manager of the tests and for a first-fit manager.

## Cost

The size test of the Memory module prints the cost of each container program at `-Os`: the program minus a baseline of the same CPU, in text and RAM. The rows below are from that test. Its toolchain line was:

```text
arm-none-eabi-g++ (Arm GNU Toolchain 15.2.Rel1 (Build arm-15.86)) 15.2.1 20251203
```

| CPU | Program | Text | RAM |
|---|---|---:|---:|
| cortex-m0plus | `Vector<int, 8, FromHeap<>>` over `Memory::Heap` (`AllocatorOf`) | 1704 | 952 |
| cortex-m0plus | `Vector<int, 8, FromHeap<>>` over `Memory::ManagedHeap` | 852 | 1228 |
| cortex-m4 | `Vector<int, 8, FromHeap<>>` over `Memory::Heap` (`AllocatorOf`) | 1628 | 952 |
| cortex-m4 | `Vector<int, 8, FromHeap<>>` over `Memory::ManagedHeap` | 816 | 1228 |

The `ManagedHeap` program holds a `CellHeapManager` of 32 cells of 32 bytes, which is 1056 bytes with its guard, and 8 entries. The RAM column includes both. The text is smaller for this program than for the `Memory::Heap` program.
