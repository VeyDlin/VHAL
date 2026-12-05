# Record

A typed record in a random-access memory: one value of a trivially copyable type, placed at a byte address and read or written through
`IRandomAccessMemory`. The same record works over an I2C EEPROM, a serial PSRAM or any other implementation of the contract, because
it holds the interface and not the driver.

Headers:

- `#include <Drivers/Memory/RandomAccess/Record.h>`: the record, `Record<T>`
- `#include <Drivers/Memory/RandomAccess/BumpAllocator.h>`: the placement, `BumpAllocator`
- `#include <Drivers/Memory/RandomAccess/IRandomAccessMemory.h>`: the contract and `MemoryRange`

## Placing a record

`BumpAllocator` reserves the next free address of a usable range. A record constructed from the allocator takes the next place:

```cpp
#include <Drivers/Memory/RandomAccess/BumpAllocator.h>
#include <Drivers/Memory/RandomAccess/Record.h>
#include <span>

// A byte memory behind the contract, for the example.
class RamMemory: public IRandomAccessMemory {
public:
    uint8 bytes[64] = {};

    uint32 GetCapacity() const override {
        return static_cast<uint32>(sizeof(bytes));
    }

    ResultStatus Read(uint32 address, std::span<uint8> data) override {
        ResultStatus status = CheckRange(GetCapacity(), address, data.size());
        if (status != ResultStatus::ok) {
            return status;
        }

        for (std::size_t index = 0; index < data.size(); index++) {
            data[index] = bytes[static_cast<std::size_t>(address) + index];
        }

        return ResultStatus::ok;
    }

    ResultStatus Write(uint32 address, std::span<const uint8> data) override {
        ResultStatus status = CheckRange(GetCapacity(), address, data.size());
        if (status != ResultStatus::ok) {
            return status;
        }

        for (std::size_t index = 0; index < data.size(); index++) {
            bytes[static_cast<std::size_t>(address) + index] = data[index];
        }

        return ResultStatus::ok;
    }
};

struct Settings {
    uint32 baud;
};

ResultStatus Save(RamMemory &memory) {
    RandomAccess::BumpAllocator allocator(memory, MemoryRange{ 0, memory.GetCapacity() });
    RandomAccess::Record<Settings> settings(allocator);
    if (settings.GetAllocation() != ResultStatus::ok) {
        return settings.GetAllocation();
    }

    return settings.Set(Settings{ 115200 });
}
```

A record can also be bound to an address the caller already knows: `Record<T>(memory, address)`. The default constructor makes a
record that is not placed in any memory: every call returns `noInit`.

## Methods

| Method | Returns | Description |
|--------|---------|-------------|
| `Record(allocator)` | | Reserves `sizeof(T)` bytes after the last reserved byte of the allocator's range |
| `Record(memory, address)` | | Binds the record to an address; the memory checks the range on each call |
| `GetAllocation()` | `ResultStatus` | `ok` when placed, the allocator's status otherwise, `noInit` for the default constructor |
| `GetAddress()` | `Result<uint32>` | The first byte of the record. An error, the allocation status, when the record is not placed |
| `Get()` | `Result<T>` | Reads the record through `IRandomAccessMemory::Read`. An error is returned, never a zero value |
| `Set(value)` | `ResultStatus` | Writes the record through `IRandomAccessMemory::Write` |
| `==`, `!=`, `<`, `>` | `Result<bool>` | Reads the record and compares it with the argument. A read error is returned, never a false |

## Rules

- **Placement.** A record that fills the range exactly is placed; one byte more is `outOfRange`. A refused record consumes nothing,
  and every call on it returns the allocation status. A record never leaves the allocator's range, so a range that ends before a
  protected part of the memory keeps every record out of that part.
- **Errors.** There is no conversion to `T` or to `Result<T>`, no assignment from `T`, and no `++` or `--`. Each of these would hide
  a bus error. Write an update as two calls: `Get()`, change the value, then `Set()`. A power cut between the two calls leaves the old
  value or the new one, and the update is not atomic.
- **No retry.** The record makes one call on the memory and returns its status. The contract has no retry policy, so a caller that
  wants one repeats the call.
- **Bytes.** `T` must be trivially copyable, checked by `static_assert`. The bytes of `T` go to the memory as they are, so padding
  bytes are written too. Use packed types for a record with padding.

## Persistent data

A record is the persistent data of a firmware: settings that survive power-off. It runs over an EEPROM today, and over an FRAM or an
MRAM when those drivers exist, with no change. A PSRAM works too, and costs nothing, but it does not survive power-off.

NOR flash is not a target. A write to NOR flash can clear bits but not set them, so a record needs an erase first, and the erase unit
is larger than the record. Records in flash come from the flash log store of #24, not from `Record<T>`.

## Layout

The address of each record is set by the order of construction: the first record takes the range start, the next takes the address
after it, and so on. Reorder the declarations, change the size of one record, or add a record in the middle, and every later record
reads the bytes that belonged to another record. The records have no names and no version numbers, so the memory cannot detect the
change. Until a layout is built at compile time with a header for each record, a firmware that changes its records must erase or
migrate the memory itself.
