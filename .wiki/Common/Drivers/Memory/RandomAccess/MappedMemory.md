# Mapped Memory

A random-access memory over a span the caller owns: memory the CPU addresses directly, such as internal RAM, or a PSRAM that the cache maps into the address space. A read or a write is a range check and a copy, so no driver and no bus are involved. A consumer of `IRandomAccessMemory` (see [Random Access Memory](README.md)) works on it the same way as on a PSRAM driver or an EEPROM.

Header:

- `#include <Drivers/Memory/RandomAccess/MappedMemory.h>`

## Using It

```cpp
#include <Drivers/Memory/RandomAccess/MappedMemory.h>
#include <array>

ResultStatus StashSample() {
	std::array<uint8, 64> storage{};
	MappedMemory memory(storage);
	std::array<uint8, 4> sample{ 1, 2, 3, 4 };
	return memory.Write(8, sample);
}
```

The view takes a `std::span<uint8>`, so an array, a span over a buffer or a span over a mapped region all work. A PSRAM mapped through the cache is one such region: once the platform has enabled the mapping, a buffer in it needs no driver.

## Methods

| Method | Returns | Description |
|--------|---------|-------------|
| `GetCapacity()` | `uint32` | The span's size, clamped to `0xFFFFFFFF`. Constant for the life of the view |
| `Read(address, data)` | `ResultStatus` | Copies `data.size()` bytes from `address` into `data` |
| `Write(address, data)` | `ResultStatus` | Copies `data.size()` bytes from `data` to `address` |

Rules:

- The view is ready from its construction. There is no `Init()`, and `GetCapacity()` is the span's size from the first call.
- A range that starts past the capacity, or that runs past it, is `outOfRange`. The check runs before the copy, so a refused call writes nothing and reads nothing.
- An empty request at the capacity is `ok`, so a transfer can end exactly at the last byte. An empty request past the capacity is `outOfRange`.
- The view does not own the span. The caller keeps the memory alive for as long as the view is used.
- The copy is `CopyBytes`, which is the same copy the other memories use. The CPU sees its own writes through the cache. A DMA engine that reads or writes the same bytes is outside the view: the caller writes the cache back or invalidates it around that transfer.

## Tests

The host tests are in `Common/Drivers/Memory/RandomAccess/.test/TestMappedMemory.cpp`, run by `./test.cmd RandomAccess`. They cover a read and a write at the start, the middle and the end, a range that runs past the end, an address and length that overflow the 32-bit capacity, and an empty span.
