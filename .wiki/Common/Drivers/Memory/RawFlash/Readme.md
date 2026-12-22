# Raw Flash

The contract of a part that is a byte array with erase units: a serial NOR chip now, a parallel NOR later. A user of raw flash codes against `IRawFlash` and does not depend on the chip or its bus.

Header:

- `#include <Drivers/Memory/RawFlash/IRawFlash.h>`

NAND is not a byte array (bad blocks, a spare area, ECC), so a NAND driver does not implement this interface. It has its own seam.

## Geometry

`GetGeometry()` returns a `RawFlashGeometry`, constant once the part is initialised:

| Field | Meaning |
|-------|---------|
| `capacity` | Bytes in the array (64-bit). Zero before the part is initialised |
| `addressUnit` | Bytes in one address unit: 1 on NOR |
| `programSize` | Bytes in one program unit. A program never crosses it |
| `eraseSize` | Bytes in the one uniform erase unit |
| `dieCount` | Equal dies in the part. 1 for a single-die part |
| `writeUnit` | Bytes in the smallest program. An address and a size are multiples of it. 1 on NOR; 2 on F1 (a half-word); 8 on G0 and G4 (a double word) |
| `rewrite` | `RewriteRule::clearBits` (NOR, and the F4 flash) lets a program AND into old data. `RewriteRule::once` (F1, G0 and G4 flash) allows one program per write unit after its erase, except all zeros |

Both new fields default to the NOR behaviour (`writeUnit` 1, `clearBits`), so an existing driver does not change.

An address is a `RawFlashAddress`: `unit` counts address units, and `offset` is the byte inside the unit. On NOR the unit is a byte and the offset is 0; a nonzero offset is `invalidParameter`.

## Operations

| Method | Does | Results |
|--------|------|---------|
| `Identify(identity)` | Reads the part's identity; this phase accepts named parts only and does not read SFDP. `PartitionFlashESP` returns the ID as read, with no named part | `notExist` when no part answers, `notRecognized` when it answers and is not the named part |
| `Read(address, data)` | Reads `data.size()` bytes at a `RawFlashAddress` | `outOfRange` past the capacity |
| `Read(address, data)` with a `uint32` byte address | The shared read of `IReadableMemory`. Checks the range against `GetCapacity()`, then reads at offset 0 | `noInit` before initialisation, `outOfRange` past the capacity |
| `GetCapacity()` | The capacity as a 32-bit byte count | 0 before initialisation |
| `Program(address, data)` | Starts a program inside one program unit | `invalidParameter` across a unit edge. Ends with `WaitReady`. `PartitionFlashESP` writes before it returns, and `WaitReady` is `ok` at once (see [PartitionFlash](../../../../Periphery/Adapter/Port/ESP32/Common/PartitionFlash.md)) |
| `Erase(address)` | Starts the erase of one erase unit | `invalidParameter` unless the address starts the unit. Ends with `WaitReady` |
| `EraseAll()` | Starts the erase of the whole part | `notSupported` where the part cannot do it |
| `IsBusy()` | `true` while a program or erase this driver started runs | |
| `WaitReady(timeoutMs)` | Waits for that operation | `ok`, or `timeout`. A timeout of 0 only polls |

`IRawFlash` derives from `IReadableMemory` (see [Random Access Memory](../RandomAccess/Readme.md)), so a read-only consumer can take one `IReadableMemory&` and read a NOR part or a PSRAM. The shared read takes a `uint32` byte address and a `uint32` capacity: the shared range check compares in 32 bits, and a part above 4 GiB reports 4 GiB - 1 from `GetCapacity()`, so the byte at the very top of such a part is only reachable through the raw read. Both `Read` overloads stay visible through `using IReadableMemory::Read;` in `IRawFlash`. A driver that declares its own raw `Read` hides them, so it repeats `using IRawFlash::Read;` (`SpiNor` does), and a concrete driver object then reaches both. Program, erase, busy and wait are unchanged, and a raw flash part still erases before a write.

The range check of the raw read is `CheckRange`, which compares in 64 bits once per call:

```cpp
#include <Drivers/Memory/RawFlash/IRawFlash.h>
#include <span>

// Reads the first program unit of a part, and checks the geometry first.
ResultStatus ReadFirstUnit(IRawFlash& flash, std::span<uint8> unit) {
	RawFlashGeometry geometry = flash.GetGeometry();
	if (geometry.capacity == 0) {
		return ResultStatus::noInit;
	}

	if (unit.size() > geometry.programSize) {
		return ResultStatus::invalidParameter;
	}

	RawFlashAddress address;
	return flash.Read(address, unit);
}
```

## Rules

- **Context:** thread context only. Every call may block for a bounded time. An interrupt never calls them.
- **Erase before write:** the caller erases first. The part only clears bits, so a program over data that is not erased keeps the AND of the old and the new value, and no error is reported.
- **Start and wait:** `Program`, `Erase` and `EraseAll` return once the part accepts the command. The caller ends the operation with `WaitReady`.
- **Busy:** a command sent while the part is busy waits for it, up to the bound of the driver, then returns `timeout`. A driver never sends a command the part would ignore.
- **Initialisation:** before a successful `Init`, `GetGeometry` returns capacity 0 and the operations return `noInit`.
- **Results:** every result is in `Common/Utilities/Result/ResultStatus.h`.

## Who implements it

- `SpiNor<AddressPolicy>` (see [SPI NOR Flash](../Nor/Readme.md)): the serial NOR driver.
- `PartitionFlashESP` (see [PartitionFlash](../../../../Periphery/Adapter/Port/ESP32/Common/PartitionFlash.md)): a data partition of the ESP32 flash table, over ESP-IDF's `esp_partition`.
- The block adapter (see [Raw Flash Block Device](../BlockDevice/RawFlash.md)) takes an `IRawFlash&` and is the consumer.
