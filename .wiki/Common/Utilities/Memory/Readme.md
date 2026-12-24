# Memory

Heap, handles and the containers that keep their data in a heap block. Namespace `Memory`, folder `Common/Utilities/Memory/`.

| Header | Contents |
|---|---|
| `Memory/Heap.h` | `Heap`, the defragmentation, lock and out-of-memory policies, pinned blocks |
| `Memory/Handle.h` | `Handle` and the entry table slot `Entry` |
| `Memory/IAllocator.h` | `IAllocator` and `AllocatorOf` (the virtual view of a heap) |
| `Memory/IPinnedAllocator.h` | `IPinnedAllocator` and `PinnedAllocatorOf` (the virtual view of the pinned blocks of a heap) |
| `Memory/Storage.h` | the storage policies `Inside`, `FromHeap`, `PinnedFromHeap` and `External` |
| `Memory/Vector.h`, `String.h` | the containers, in the storage a policy names |
| `Memory/PoolAllocator.h`, `SharedPtr.h` | a pool and a shared object, each with an explicit allocator; a pool may have pinned blocks |
| `Memory/ManagedHeap.h` | `ManagedHeap`, a heap over a manager that the user writes |
| `Memory/HeapManager.h` | the concept `HeapManager`: the two functions `Take` and `Give` that a manager has |
| `Memory/HeapPolicies.h` | `NoLock`, `NoOom` and `OomHandler`, the policies of the heaps |
| `Memory/HeapManagerCheck.h` | `CheckHeapManager` and `HeapManagerFault`, the check of a manager against the contract |

## Heap

```cpp
#include <Utilities/Memory/Heap.h>
#include <Utilities/Memory/IAllocator.h>
#include <cstdint>

uint8_t buffer[4096];
Memory::Heap<> heap{buffer, sizeof(buffer)};           // external buffer
Memory::Heap<> owned(4096);                            // internal buffer, from operator new[]

Memory::AllocatorOf<Memory::Heap<>> adapter(heap);     // the same heap as an IAllocator, for containers

void Use() {
	Memory::Handle block = heap.Allocate(64);
	void* data = block.Data();                         // valid until the next call that can move the block
	heap.Deallocate(block);
	(void)owned;
	(void)data;
	(void)adapter;
}
```

The template takes three policies. Each one has a default, so `Memory::Heap<>` is the plain heap.

| Parameter | Default | Other choices |
|---|---|---|
| Defragmentation | `NoDefrag` (no block moves) | `IncrementalDefrag<N>` (N steps per `Defragment()`), `BatchDefrag<N>` (the same), `ThresholdDefrag<Percent>` (one step when fragmentation reaches Percent) |
| Lock | `NoLock` (no lock code) | any type with `static void Lock()` and `static void Unlock()` |
| Out of memory | `NoOom` (nothing happens) | `OomHandler<&Function>`: calls `Function()` when a request is refused |

```cpp
#include <Utilities/Memory/Heap.h>
#include <cstdint>

void OnFull() {
}

uint8_t buffer[256];
Memory::Heap<Memory::IncrementalDefrag<4>, Memory::NoLock, Memory::OomHandler<&OnFull>> heap{buffer, sizeof(buffer)};
```

Queries: `TotalBytes()` (usable capacity), `UsedBytes()` (sizes of the used blocks), `FreeBytes()` (the unallocated tail, less the entry table, plus the free blocks), `FragmentationPercent()` (free bytes between used blocks, as a share of the used region), `IsConstructed()` (debug builds only check it; always true with `NDEBUG`).

Heap objects are not copyable. A heap does not derive from `IAllocator`, so a program that names the heap type pays for no virtual call. Code that takes any heap at run time takes an `IAllocator&`, and a heap is passed through an adapter. The adapter must not outlive the heap.

## Handle

A `Handle` is an index into the entry table with a generation. `Data()` returns the current address, `Size()` the size of the request, and `IsValid()` is false for an empty handle, a freed block, and a copy whose slot was reused. Only a `Handle` stays valid across `Defragment()`. Copies of a handle are valid until the block is freed.

A handle of another heap, or of a pool, is ignored by `Deallocate` and `IsPinned`. `Reallocate` copies its data into a new block of this heap and leaves the old block to its owner.

## Blocks

Each block has a 12-byte header on a 32-bit target: the entry, the size, the free and pinned flags and the offset from the header to the data. The entry of a block holds the same offset, so `Deallocate` and `Reallocate` find the header from the handle without a walk over the blocks. The data of a movable block is 8-byte aligned. When a block moves, its data keeps its alignment because the offset is set again for the new position.

Only the header lookup avoids the walk. Freeing a block walks the blocks from the start to find the block before it, because a block has no link to its predecessor. So `Deallocate` costs one step per block before the freed one, not a constant.

Freed blocks merge with the free blocks next to them. Free space at the end of the used data returns to the unallocated tail.

## Pinned blocks

A pinned block is a block that never moves. It is for code that keeps a pointer to the data: an interrupt, a DMA transfer, a kernel object.

```cpp
#include <Utilities/Memory/Heap.h>
#include <cstdint>

uint8_t buffer[256];
Memory::Heap<> heap{buffer, sizeof(buffer)};

void UsePinned() {
	void* storage = heap.AllocatePinned(64, alignof(uint32_t));   // nullptr when refused
	Memory::Handle pinned = heap.AllocatePinnedHandle(64, 8);     // the same block, with a handle
	heap.Deallocate(pinned);                                      // refused: the block stays valid
	heap.Reallocate(pinned, 128);                                 // refused: returns an invalid handle
	heap.ReleasePinned(storage);                                  // the only way to free it
}
```

Rules:
- The alignment is a power of two, up to 64 bytes. Another value is refused with `nullptr` or an invalid handle.
- `Defragment()` and `DefragStep()` never move a pinned block. The defragmenter skips a pinned block: the free space in front of it stays where it is, and the blocks behind it can still move.
- `ReleasePinned()` ignores a pointer that is not a pinned block.
- A refused request for a pinned block calls the out-of-memory policy, as a movable request does.

Placement rule: a pinned block is placed by the same first fit as a movable block. A pinned block is not placed at an end of the arena (measurements below).

A program that calls only `Allocate`, `Deallocate` and `Reallocate` carries none of the aligned and pinned code. The default path and the pinned path are separate instantiations, and the pinned one exists only in a program that calls `AllocatePinned` or `AllocatePinnedHandle`.

## Pinned allocator

`IPinnedAllocator` is the virtual view of pinned blocks, as `IAllocator` is the view of handle blocks. `IAllocator` does not change, so a program that uses only `IAllocator` has no pinned code. A caller that needs pinned blocks takes an `IPinnedAllocator&`, and an allocator without pinned blocks is a compile error when it is given one.

```cpp
#include <Utilities/Memory/Heap.h>
#include <Utilities/Memory/IPinnedAllocator.h>
#include <Utilities/Memory/PoolAllocator.h>
#include <cstdint>

uint8_t arena[512];
Memory::Heap<> heap{arena, sizeof(arena)};
Memory::PinnedAllocatorOf<Memory::Heap<>> heapPinned(heap);   // a heap as IPinnedAllocator

Memory::PoolAllocator<32, 4, true> pool;                      // a pool with pinned blocks
Memory::IPinnedAllocator& pinned = pool;

void UsePinned() {
	void* dma = pinned.AllocatePinned(32, 8);                 // nullptr when no block fits
	pinned.ReleasePinned(dma);
	void* fromHeap = heapPinned.AllocatePinned(64, 16);
	heapPinned.ReleasePinned(fromHeap);
}
```

Rules:
- `PinnedAllocatorOf<HeapType>` forwards to `HeapType::AllocatePinned()` and `ReleasePinned()`, so the heap's rules above apply. The heap must outlive the adapter.
- `PoolAllocator<BlockSize, BlockCount, true>` derives from `IPinnedAllocator`. A pinned block comes from the pool's free list, so the pool's blocks are shared between the handle path and the pinned path. A pinned block is not handed out by `Allocate` until it is released.
- A pool block has the alignment of a pointer, and the blocks follow each other at a stride rounded up to that alignment. `AllocatePinned()` takes the first free block whose address has the requested alignment, and returns `nullptr` when no free block has it. The alignment must be a power of two. On a Cortex-M0+, where a pointer is 4 bytes, a pool may have no block aligned to 8, so `AllocatePinned(size, 8)` can return `nullptr` on every call. A heap places its pinned block at the requested alignment, so this limit is the pool's alone.
- `ReleasePinned()` ignores `nullptr`, a pointer inside a block, a pointer outside the pool, a block of the handle path, and a block that is already free.
- `PoolAllocator<BlockSize, BlockCount>` (the default `false`) has no pinned functions and no pinned flags. Its size is in the `PoolAllocator<32, 2>, IAllocator` row of `.test/size/Size.cmake`: 408 bytes of text and 120 bytes of RAM on a Cortex-M0+, and 404 and 120 on a Cortex-M4, at `-Os`. The same program with `PoolAllocator<32, 2, true>` costs 564 and 128 on a Cortex-M0+, and 536 and 128 on a Cortex-M4, which is why the pinned part is off by default.

## Interrupts

Allocation (`Allocate`, `Reallocate`, `AllocatePinned`, `AllocatePinnedHandle`) is not for an interrupt. Debug builds assert `!System::IsInterrupt()` on each of these calls, through `SystemAssert`. The check is compiled out with `NDEBUG`. A port provides `System::IsInterrupt()`.

## Heap managers

A program can write its own heap algorithm: a class with two functions, `Take` and `Give`. `Memory::ManagedHeap` makes a heap of it, and the containers take that heap like any other. The contract of a manager, a complete example, the pinned blocks, the lock and the check of a manager are on the [Heap manager](HeapManager.md) page.

## Containers

`Vector` and `String` take a storage policy as their last template argument, as `RingBuffer` does. The policy says where the elements are:

| Policy | Memory | Ready |
|---|---|---|
| `Memory::Inside` (the default) | a member array of the container | always true |
| `Memory::FromHeap<AllocatorType, Grow>` | a block from an allocator | false when the allocator refuses the block |
| `Memory::External` | the span passed to the constructor | false when the span holds fewer than Capacity elements |

`Capacity` is the initial capacity for `FromHeap` and the whole capacity for `Inside` and `External`. Only `FromHeap` may grow past it. The allocator type is folded into the policy: `Memory::FromHeap<>` is `IAllocator`, chosen at run time, and `Memory::FromHeap<Memory::Heap<>>` calls a heap type directly with no virtual table. A heap type is any type with `Allocate`, `Deallocate` and `Reallocate`, such as `Memory::ManagedHeap`. `Grow` is an option of the policy, true by default; with `Grow` false a heap block holds `Capacity` elements and a push past them is refused with `filled`.

```cpp
#include <Utilities/Memory/Heap.h>
#include <Utilities/Memory/String.h>
#include <Utilities/Memory/Vector.h>
#include <cstdint>
#include <span>

uint8_t arena[512];
Memory::Heap<> heap{arena, sizeof(arena)};
Memory::AllocatorOf<Memory::Heap<>> allocator(heap);

Memory::Vector<int, 8> fixed;                                  // a static vector
Memory::Vector<int, 8, Memory::FromHeap<>> grown(&allocator);  // a heap vector, grows past 8
int memory[8] = {};
Memory::Vector<int, 8, Memory::External> borrowed{std::span<int>(memory)};

Memory::String<16> name("sensor");                             // a static string
Memory::String<16, Memory::FromHeap<>> text("hello", &allocator);
```

A write on a fixed container that is full returns `ResultStatus::filled`; a write on a storage that is not ready returns `notReady`; a refused allocator returns `outOfMemory`. A push never crashes. `Front()`, `Back()` and `At(index)` return a pointer, which is null when the container is empty or the index is past the end. `operator[]` has the precondition `index < Size()` and asserts it.

`String` keeps its text as a `char` vector with a terminator and provides Capacity characters plus the terminator. `String::ToView()` returns a `std::string_view`. `String::Substr` builds its result from the output string's storage when that storage can make memory, and from the source string's otherwise; an `External` string cannot make the separate memory a substring needs, so `Substr` refuses it.

`SharedPtr` is compared with `std::shared_ptr`. `std::shared_ptr` allocates its control block from `operator new` (or from an allocator through `std::allocate_shared`), and the object it points to stays at the address it was given. `Memory::SharedPtr` keeps the object in a heap block and reaches it through a `Handle`, so the object follows a block that `Defragment()` moves. It takes the allocator it is given and no other. It is kept for that reason.

## Storage

`Utilities/Memory/Storage.h` holds the storage policies. A policy provides two storages:

```text
typename Policy::template Storage<ElementType, Capacity>            // slots that are assigned
typename Policy::template ContainerStorage<ElementType, Capacity>   // elements that are constructed
```

`Storage` is for `RingBuffer`, `PacketQueue` and the VUB buffers: the slots are assigned, so a slot holds a constructed element from the start. `ContainerStorage` is for `Vector` and `String`: only the elements up to `Size()` are constructed, and the rest of the memory holds no object.

Both have `Ready()` and `Data()`. `ContainerStorage` also has `Capacity()`, `Reserve(newCapacity)` and the constant `Growth`. The full contract is on the [Storage](Storage.md) page.

| Policy | Ring storage | Container storage |
|---|---|---|
| `Memory::Inside` | `std::array<ElementType, Capacity>` | raw bytes aligned for `ElementType` |
| `Memory::FromHeap<AllocatorType, Grow>` | not offered | a movable block of the allocator; `Reserve` reallocates it when `Grow` |
| `Memory::PinnedFromHeap<heap>` | a pinned block of `heap` | not offered |
| `Memory::External` | the caller's span | the caller's span |

```cpp
#include <Utilities/Memory/Heap.h>
#include <Utilities/Memory/Storage.h>
#include <cstdint>

alignas(8) uint8_t arena[512];
Memory::Heap<> heap{arena, sizeof(arena)};            // namespace scope: the pinned policy needs a static object

void Fill() {
	Memory::PinnedFromHeap<heap>::Storage<uint32_t, 8> block; // 8 uint32 in a pinned block
	block.Data()[0] = 1;                                      // the block does not move
}
```

Rules for `PinnedFromHeap`:
- The heap is a static object with external linkage. The heap object is constructed before a `PinnedFromHeap` storage is built and is destroyed after it, because the storage gives its block back to the heap in its destructor. A debug build asserts this, through the magic word that the heap sets in its constructor. A static storage in another translation unit may be constructed before the heap, so such a container is a function-local static, or it is created after the heap is initialised in `main`.
- The heap is a `Memory::Heap` or a `Memory::ManagedHeap`: any static object with `AllocatePinned()`, `ReleasePinned()` and `IsConstructed()`. See [Heap manager](HeapManager.md).
- A pinned block is aligned to `alignof(ElementType)` or more. `Data()` stays valid until the storage is destroyed. An interrupt or a DMA may keep the pointer.
- `Reallocate` and `Deallocate` refuse a pinned block, and only `ReleasePinned` frees it.
- A `PinnedFromHeap` storage cannot be copied, only moved. A move takes the block: the target holds it, and the source keeps no block and is not ready. A container that moves its storage must reset its own state too, as `RingBuffer` does.
- With `NDEBUG`, the magic word and the assert are compiled out.

A `FromHeap` container storage keeps a `Handle`, not a raw pointer, so a heap defragmentation may move its block; `Data()` names the current address and the elements move with it. The allocator must outlive the storage. An allocator that cannot give a block aligned for `ElementType` leaves the storage not ready, and the container then refuses every write.

## Measurements

Object sizes, Cortex-M0+ and Cortex-M4F (`arm-none-eabi-g++` 15.2, `-std=c++23 -Os -fno-exceptions -fno-rtti`, `sizeof` values read from the compiled image; the same on both targets):

| Type | Size |
|---|---|
| `Heap<>` | 24 B with debug checks, 20 B with `NDEBUG` |
| `BlockHeader` | 12 B |
| `Handle` | 8 B |
| `Entry` | 16 B |

Header layout, Cortex-M0+ (layout arithmetic, not measured on a target):
- Option A, an 8-byte aligned header: 16 B of header per block, always.
- Option B, the chosen layout: a 12-byte header, and the data starts at the next 8-byte boundary. The data offset is 12 B when the header is at 4 mod 8 and 16 B when it is at 0 mod 8, so the header costs 12 B or 16 B per block.

Text of the linked image, the `text` column of `arm-none-eabi-size`, which includes the read-only data. Link line: `arm-none-eabi-g++ -std=c++23 -fno-exceptions -fno-rtti -Os -ffunction-sections -fdata-sections -Wl,--gc-sections --specs=nano.specs --specs=nosys.specs`, with `-mcpu=cortex-m0plus -mthumb` for M0+ and `-mcpu=cortex-m4 -mthumb -mfpu=fpv4-sp-d16 -mfloat-abi=hard` for M4F, and `-DNDEBUG` for the `NDEBUG` columns. Each program is a `main` with a `Heap<>` over a 512-byte static buffer, used only through the container. A stub defines `System::IsInterrupt()` and `System::Abort()`.

| Program | M0+ text | M0+ RAM | M4F text | M4F RAM |
|---|---|---|---|---|
| `Memory::Vector<int, 8>`, 32 `PushBack`, read each element | 96 | 36 | 104 | 36 |
| `Memory::Vector<int, 8, Memory::FromHeap<>>`, 32 `PushBack`, read each element | 1704 | 952 | 1628 | 952 |
| `Memory::Vector<int, 8, Memory::FromHeap<Memory::Heap<>>>`, 32 `PushBack`, read each element | 1640 | 944 | 1560 | 944 |
| `Memory::Vector<int, 8, Memory::FromHeap<>>` over `Memory::ManagedHeap` (a cell manager, see [Heap manager](HeapManager.md)), 32 `PushBack`, read each element | 852 | 1228 | 816 | 1228 |
| `Memory::Vector<int, 8, Memory::External>`, 32 `PushBack`, read each element | 124 | 48 | 136 | 48 |
| `Memory::String<8>`, `"hello"`, `Append(" world")`, read each character | 345 | 16 | 353 | 16 |
| `Memory::String<8, Memory::FromHeap<>>`, the same calls | 2004 | 952 | 1972 | 952 |
| `Memory::String<8, Memory::FromHeap<Memory::Heap<>>>`, the same calls | 1937 | 944 | 1893 | 944 |
| `Memory::String<8, Memory::External>`, the same calls | 413 | 28 | 413 | 28 |

The measured programs are in `Common/Utilities/Memory/.test/size`; `./test.cmd Memory -V` prints the table. The RAM column is the program's data plus bss, which is the container and its storage; the heap rows include their 512-byte arena and the block. The `FromHeap` rows of a heap type do not pay for the virtual table of `IAllocator`; the `IAllocator` rows do.

Placement of pinned blocks (prototype, host, 4096-byte arena, 50000 steps, 20 percent of the requests are pinned, two defragmentation steps per step; `Mean` is the mean over all steps):

| Live slots | Rule | Mean fragmentation | Mean largest free block | Movable refused (count) | Pinned refused (count) |
|---|---|---|---|---|---|
| 24 | skip (chosen) | 12.8 % | 2192 B | 0 | 0 |
| 24 | end of arena | 33.4 % | 1760 B | 0 | 0 |
| 40 | skip (chosen) | 11.7 % | 1056 B | 63 | 2 |
| 40 | end of arena | 28.8 % | 877 B | 84 | 0 |
| 60 | skip (chosen) | 9.1 % | 313 B | 3465 | 114 |
| 60 | end of arena | 13.5 % | 296 B | 3505 | 95 |

Text of the end-of-arena rule in the prototype is 560 B against 240 B for the chosen rule. The chosen rule keeps pinned blocks in the same first fit and lets the defragmenter skip them.

Measurement notes: the placement numbers come from a prototype with the same layout rules as the heap, not from the heap itself. Two seeds gave the same ordering at each load.
