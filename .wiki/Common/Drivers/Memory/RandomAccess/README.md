# Random Access Memory

The contracts of a byte-addressable memory: a readable memory (`IReadableMemory`) and a memory that is also writable with no erase
and no busy (`IRandomAccessMemory`). A serial PSRAM implements the second (see [Serial PSRAM](../PSRAM/README.md)). The raw flash
contract (`IRawFlash`) is separate; its read half can adopt `IReadableMemory` later, when a consumer needs one read view of both.

Header:

- `#include <Drivers/Memory/RandomAccess/IRandomAccessMemory.h>`: both contracts

## The contracts

| Contract | Method | Meaning |
|----------|--------|---------|
| `IReadableMemory` | `GetCapacity()` | Bytes in the memory. Constant once the part is initialised |
| | `Read(address, data)` | Reads `data.size()` bytes at a byte address |
| `IRandomAccessMemory` | `Write(address, data)` | Writes `data.size()` bytes; it replaces them and needs no erase |

Rules:

- **Context:** `Read` and `Write` are thread context only and may block for a bounded time. `GetCapacity` is constant and callable
  from any context.
- **Initialisation:** before a successful initialisation `GetCapacity` returns 0, and the calls return `noInit`.
- **Range:** `address` and `data.size()` must lie inside the capacity; a range past it is `outOfRange`. An empty range at the
  capacity is `ok`. The shared check is `CheckRange(capacity, address, size)`, which compares in 64 bits once per call.

A part with erase units, such as a NOR flash, is not a random-access memory: it has a program unit, an erase unit and a busy state,
and a write clears bits instead of replacing them. It keeps the `IRawFlash` contract. A PSRAM has none of those, so it implements
`IRandomAccessMemory` and a caller cannot erase it or wait for it.

## Reading through the contract

```cpp
#include <Drivers/Memory/RandomAccess/IRandomAccessMemory.h>
#include <span>

// Reads a range through the contract, so the caller does not depend on the part or its bus.
ResultStatus ReadRange(IReadableMemory& memory, uint64 address, std::span<uint8> out) {
	return memory.Read(address, out);
}
```

A read-only consumer takes `IReadableMemory&`, and a consumer that writes takes `IRandomAccessMemory&`. The PSRAM driver is the
first implementation; a RAM window or a file buffer can be another.
