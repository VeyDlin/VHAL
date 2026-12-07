# Vector

A sequence of elements in a storage that the last template argument names. Header `Utilities/Memory/Vector.h`, namespace `Memory`.

```text
template <typename T, std::size_t CapacityLimit, typename Policy = Inside>
class Vector;
```

| Form | Memory | Grows past `CapacityLimit` |
|---|---|---|
| `Vector<T, Capacity>` | a member array of the vector | no |
| `Vector<T, Capacity, Memory::FromHeap<>>` | a block of an `IAllocator`, chosen at run time | yes |
| `Vector<T, Capacity, Memory::FromHeap<Memory::Heap<>>>` | a block of a named heap type, called directly | yes |
| `Vector<T, Capacity, Memory::External>` | a span the caller gives | no |

`Capacity` is the initial capacity for `FromHeap` and the whole capacity for `Inside` and `External`. A `FromHeap` vector may grow past it; `FromHeap<AllocatorType, false>` holds `Capacity` elements and refuses past them like a fixed vector. The storage policies are on the [Storage](Storage.md) page.

## Construction

```cpp
#include <Utilities/Memory/Heap.h>
#include <Utilities/Memory/Vector.h>
#include <cstdint>
#include <span>

alignas(8) std::uint8_t arena[512];
Memory::Heap<> heap{arena, sizeof(arena)};
Memory::AllocatorOf<Memory::Heap<>> allocator(heap);
int memory[8] = {};

void Build() {
	Memory::Vector<int, 8> fixed;                                  // static storage, needs no heap
	Memory::Vector<int, 8, Memory::FromHeap<>> grown(&allocator);  // run-time allocator
	Memory::Vector<int, 8, Memory::FromHeap<Memory::Heap<>>> direct(&heap);
	Memory::Vector<int, 8, Memory::External> borrowed{std::span<int>(memory)};

	fixed.PushBack(1);
	grown.PushBack(1);
	direct.PushBack(1);
	borrowed.PushBack(1);
}
```

A `FromHeap` vector with no allocator has no memory. It is not ready, every write returns `notReady`, and no call crashes. This is the case that the earlier audit reached through a missing default heap.

## Statuses

Every operation that can write returns `ResultStatus`:

| Status | Meaning |
|---|---|
| `ok` | the operation completed |
| `notReady` | the storage has no memory, so the vector holds no elements |
| `filled` | the vector is fixed and full; the elements are unchanged |
| `outOfMemory` | the allocator refused a larger block; the elements and the capacity are unchanged |
| `outOfRange` | the index is past the end, or the capacity would overflow the byte count |

`PushBack`, `Insert`, `Reserve`, `Resize`, `Assign` and `Ready` report it; `EmplaceBack` returns the new element or `nullptr`.

```cpp
#include <Utilities/Memory/Vector.h>

bool FillToTwo() {
	Memory::Vector<int, 2> values;
	if (values.PushBack(1) != ResultStatus::ok) {
		return false;
	}
	if (values.PushBack(2) != ResultStatus::ok) {
		return false;
	}
	return values.PushBack(3) == ResultStatus::filled;
}
```

## Access

`Front()`, `Back()` and `At(index)` return a pointer to the element, or `nullptr` when the vector is empty or the index is past the end. `operator[]` returns a reference and has the precondition `index < Size()`; a debug build asserts it, so use `At` when the index may be wrong.

```cpp
#include <Utilities/Memory/Vector.h>
#include <cstddef>

int Sum(const Memory::Vector<int, 4>& values) {
	int sum = 0;
	for (std::size_t index = 0; index < values.Size(); index++) {
		const int* value = values.At(index);
		if (value != nullptr) {
			sum += *value;
		}
	}
	return sum;
}
```

## Editing

`PushBack`, `EmplaceBack`, `PopBack`, `Insert`, `Erase`, `EraseRange`, `Find`, `Contains`, `Clear`, `Reserve`, `Resize`, `Assign`, `Data`, `Size`, `Capacity`, `Empty`, `Ready` and the range `begin`/`end` are offered. `PushBack` of an element that lies in the vector's own buffer copies it before a growth may move the buffer. `EmplaceBack` builds the element before a growth when the vector is full, for the same reason.

An `External` vector has no memory of its own beyond the span, so a copy of one is empty and not ready; `Assign` copies into the span when the target has one. A `FromHeap` copy takes the allocator of the source.

## Growth

A `FromHeap` vector grows from empty to 4 elements, then doubles. The growth is an option of the policy and not a policy of its own: only a heap block can be replaced by a larger one, so an `Inside` or `External` vector has nothing to grow with, and a fixed heap vector is the same storage with `Grow` false. The block is a movable block, so a heap defragmentation may move it; the vector reads its address through the `Handle` and keeps its elements.

```cpp
#include <Utilities/Memory/Heap.h>
#include <Utilities/Memory/Vector.h>
#include <cstdint>

alignas(8) std::uint8_t arena[256];
Memory::Heap<Memory::IncrementalDefrag<4>> heap(arena, sizeof(arena));
Memory::AllocatorOf<Memory::Heap<Memory::IncrementalDefrag<4>>> allocator(heap);

void GrowAndCompact() {
	Memory::Vector<int, 4, Memory::FromHeap<>> values(&allocator);
	for (int value = 0; value < 10; value++) {
		values.PushBack(value);       // grows past the four elements of the initial block
	}
	heap.Defragment();               // the block may move
	int* first = values.At(0);       // the address is read again
	(void)first;
}
```

## Measurements

Cortex-M0+ and Cortex-M4F, `-Os`, text and RAM of a linked program minus the same program with no vector (see the [Memory page](README.md) for the link line):

| Program | M0+ text | M0+ RAM | M4F text | M4F RAM |
|---|---|---|---|---|
| `Vector<int, 8>`, 32 pushes, read each element | 96 | 36 | 104 | 36 |
| `Vector<int, 8, FromHeap<>>`, the same calls | 1704 | 952 | 1628 | 952 |
| `Vector<int, 8, FromHeap<Heap<>>>`, the same calls | 1640 | 944 | 1560 | 944 |
| `Vector<int, 8, External>`, the same calls | 124 | 48 | 136 | 48 |

The `FromHeap` rows include the heap's allocator, once per program, and the arena of the probe. The `Inside` and `External` rows carry no heap code; they differ by the storage itself.
