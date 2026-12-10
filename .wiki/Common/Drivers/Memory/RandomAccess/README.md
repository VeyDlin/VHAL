# Random Access Memory

The contracts of a byte-addressable memory: a readable memory (`IReadableMemory`) and a memory that is also writable with no erase
and no busy (`IRandomAccessMemory`). A serial PSRAM and an I2C EEPROM implement the second. The same folder holds the two helpers
that every implementation shares: the bump allocator that places a record in a usable range, and the typed record itself. A memory
the CPU addresses directly, such as a RAM span or a PSRAM mapped through the cache, is a view with [MappedMemory](MappedMemory.md). The raw
flash contract (`IRawFlash`) derives from `IReadableMemory`, so its read half is this contract, and its program, erase and busy
rules stay its own.

Headers:

- `#include <Drivers/Memory/RandomAccess/IRandomAccessMemory.h>`: both contracts and `MemoryRange`
- `#include <Drivers/Memory/RandomAccess/BumpAllocator.h>`: the placement, `BumpAllocator`
- `#include <Drivers/Memory/RandomAccess/Record.h>`: a typed record, `Record<T>`
- `#include <Drivers/Memory/RandomAccess/MappedMemory.h>`: a view over a caller's span, `MappedMemory` (see [MappedMemory](MappedMemory.md))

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
  capacity is `ok`. The shared check is `CheckRange(capacity, address, size)`, which compares a 32-bit address with a 32-bit
  capacity once per call; the size is a `size_t`.
- **Address width:** an address and `GetCapacity()` are 32-bit. Every byte-addressable part this tree drives is below 4 GiB, and the
  narrower type keeps the range check and the drivers' address math free of 64-bit division.

A part with erase units, such as a NOR flash, is not a random-access memory: it has a program unit, an erase unit and a busy state,
and a write clears bits instead of replacing them. It keeps the `IRawFlash` contract. A PSRAM and a serial EEPROM have none of those,
so they implement `IRandomAccessMemory` and a caller cannot erase them or wait for them. The EEPROM splits its writes at page edges
and waits for its write cycle inside `Write`, so the contract still holds.

## The usable range and the allocator

A memory can be larger than the part a caller may use: the upper half of the 24AA02E48 is permanently write-protected. `MemoryRange`
names such a window, with `start` included and `end` excluded. `BumpAllocator` hands out the next free address of the window and
never reuses one:

```cpp
#include <Drivers/Memory/RandomAccess/BumpAllocator.h>
#include <Drivers/Memory/RandomAccess/IRandomAccessMemory.h>

// A memory and the part of it that accepts records: from byte 4 to byte 36.
ResultStatus PlaceRecord(IRandomAccessMemory& memory, uint32 size) {
    RandomAccess::BumpAllocator allocator(memory, MemoryRange{ 4, 36 });
    Result<uint32> address = allocator.Allocate(size);
    if (address.IsErr()) {
        return address.Error();
    }
    return ResultStatus::ok;
}
```

`Allocate(size)` returns `outOfRange` when the range is not inside the memory or the size does not fit. A refused allocation
consumes nothing, so a smaller size still gets the old next address. An empty allocation is accepted, even at the end. The allocator
is not part of the memory contract: it only hands out addresses, and the memory's `Read` and `Write` are the data path.

## Records

`Record<T>` is a typed value placed by the allocator and read or written through the memory contract. It is the persistent-data wrapper of
a firmware: the same record works over an EEPROM, an FRAM or a PSRAM. NOR flash is not a target, because it needs an erase; records
in flash come from the flash log store of #24. See [Record](Record.md) for its methods, its error rules and its layout.

## Reading through the contract

```cpp
#include <Drivers/Memory/RandomAccess/IRandomAccessMemory.h>
#include <span>

// Reads a range through the contract, so the caller does not depend on the part or its bus.
ResultStatus ReadRange(IReadableMemory& memory, uint32 address, std::span<uint8> out) {
	return memory.Read(address, out);
}
```

A read-only consumer takes `IReadableMemory&`, and a consumer that writes takes `IRandomAccessMemory&`. The PSRAM driver and the I2C
EEPROM driver are the implementations; a RAM window or a file buffer can be another.
