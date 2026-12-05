# String

A terminated text of up to `Capacity` characters in a storage that the last template argument names. Header `Utilities/Memory/String.h`, namespace `Memory`.

```text
template <std::size_t CapacityLimit, typename Policy = Inside>
class String;
```

| Form | Memory | Grows past `CapacityLimit` |
|---|---|---|
| `String<Capacity>` | a member array of the string | no |
| `String<Capacity, Memory::FromHeap<>>` | a block of an `IAllocator`, chosen at run time | yes |
| `String<Capacity, Memory::FromHeap<Memory::Heap<>>>` | a block of a named heap type, called directly | yes |
| `String<Capacity, Memory::External>` | a span of `Capacity + 1` characters that the caller gives | no |

`String` keeps its characters in a `char` vector of `Capacity + 1` elements, so the terminator fits. The policy, the capacity and the growth follow `Vector`; see [Vector](Vector.md) and [Storage](Storage.md).

## Construction and text

```cpp
#include <Utilities/Memory/Heap.h>
#include <Utilities/Memory/String.h>
#include <cstdint>
#include <span>

alignas(8) std::uint8_t arena[512];
Memory::Heap<> heap{arena, sizeof(arena)};
Memory::AllocatorOf<Memory::Heap<>> allocator(heap);
char memory[17] = {};

void Build() {
	Memory::String<16> fixed("sensor");                              // static storage, needs no heap
	Memory::String<16, Memory::FromHeap<>> grown("hello", &allocator);
	Memory::String<16, Memory::FromHeap<Memory::Heap<>>> direct("hello", &heap);
	Memory::String<16, Memory::External> borrowed{"hello", std::span<char>(memory)};

	fixed.Append(" one");
	grown.Append(" world");
	direct.Append(" world");
	borrowed.Append(" world");
}
```

`Length()` is the number of characters without the terminator, `Empty()` is `Length() == 0`, `Data()` returns the terminated text and `""` for an empty string, and `ToView()` returns a `std::string_view`. `At(index)` returns a pointer to the character or `nullptr` past the end; `operator[]` has the precondition `index < Length()` and asserts it.

A `String` with no allocator, over `FromHeap`, and a string too long for its static storage are empty: the constructor cannot report the failure, so the checked member functions are the place to look for one.

## Statuses

The writes return `ResultStatus`: `ok`, `notReady`, `filled`, `outOfMemory`, `outOfRange`, with the meaning of [Vector](Vector.md). `Append` and `Insert` take a text or a character and leave the text unchanged on a refusal. `Assign` and `Substr` report their memory refusal the same way.

```cpp
#include <Utilities/Memory/String.h>

bool Fit() {
	Memory::String<3> text("abc");
	if (text.Append('d') != ResultStatus::filled) {
		return false;
	}
	return text.ToView() == std::string_view("abc");
}
```

## Editing

`Append` (a text, a character or another string), `Insert`, `Erase`, `Clear`, `Find`, `Contains`, `StartsWith`, `EndsWith`, `Substr`, `Assign`, `Length`, `Empty`, `Data`, `At`, `ToView` and `Ready` are offered. `Append`, `Insert` and `Assign` copy a text that lies in the string's own buffer before the buffer may move; `Insert` copies it into a sibling vector first, because the insertion rewrites the region around it. A self-append needs no copy: the source ends where the appended text begins.

`Substr` builds its result from the output string's storage when that storage has an allocator or a static array, and from the source string's otherwise. An `External` output string has no memory of its own, so `Substr` refuses a non-empty substring into it. On a refusal the output and the source are unchanged.

## Measurements

Cortex-M0+ and Cortex-M4F, `-Os`, text and RAM of a linked program minus the same program with no string (see the [Memory page](README.md) for the link line):

| Program | M0+ text | M0+ RAM | M4F text | M4F RAM |
|---|---|---|---|---|
| `String<8>`, `"hello"`, `Append(" world")`, read each character | 345 | 16 | 353 | 16 |
| `String<8, FromHeap<>>`, the same calls | 2056 | 952 | 2020 | 952 |
| `String<8, FromHeap<Heap<>>>`, the same calls | 1937 | 944 | 1893 | 944 |
| `String<8, External>`, the same calls | 413 | 28 | 413 | 28 |

The `FromHeap` rows include the heap's allocator and the arena of the probe.
