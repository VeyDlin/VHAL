# Flash log

An append-only store of records `(key, payload)` over the erase units of an `IRawFlash`. The latest valid record of a key wins, and a remove is a record of length 0. After a power cut at any byte, and a reboot that runs `Init`, each key reads its old value or its new one, never garbage. It works on the MCU flash (`InternalFlash`) and on an external SPI NOR alike.

Header:

- `#include <Drivers/Memory/FlashLog/FlashLog.h>`

```cpp
#include <Drivers/Memory/FlashLog/FlashLog.h>
#include <Drivers/Memory/RawFlash/IRawFlash.h>
#include <array>

void UseLog(IRawFlash& part) {
	FlashLog<32> log;
	std::array<uint8, 4> payload = {1, 2, 3, 4};
	std::array<uint8, 32> buffer{};
	uint32 length = 0;

	if (log.Init(part) != ResultStatus::ok) {
		return;
	}

	log.Write(7, std::span<const uint8>(payload));
	log.Read(7, std::span<uint8>(buffer), length);
	log.Remove(7);
}
```

## Template parameter

`FlashLog<MaxPayload>` takes the largest payload in bytes, 1 to 65535. The compile-time check refuses `MaxPayload` 0 or above 65535. The payload is not stored in RAM beyond one record buffer on the stack, of `MaxPayload + 8 + 15` bytes, so the bound sets the stack use of a call.

## FlashGroupLog

Writes of several records that are all visible or none after a power cut are in [`FlashGroupLog`](FlashGroupLog.md), a separate class with the same unit and record format plus one more record marker. A region belongs to one of the two classes: a plain `FlashLog` reads a group's member record as broken. `FlashEeprom` uses `FlashGroupLog`.

## Geometry

`Init` reads the part's geometry and refuses a configuration with `invalidParameter`:

| Rule | Why |
|------|-----|
| `addressUnit` is 1 | The log addresses bytes, so NAND-shaped parts are not supported |
| `capacity` is a whole number of `eraseSize` units, at least two | The log rotates over the units, and a single unit could not be erased while it holds data |
| `writeUnit` is a power of two, 1 to 16, and divides `eraseSize` and `programSize` | A record is padded to a whole write unit, and the unit header is at least 8 bytes |
| One unit holds the header, the copy-complete record and a record of `MaxPayload` | A compaction writes the live records of one unit into the next |

A `capacity` of 0 is `noInit`. The log covers the whole part.

## Operations

| Method | Does | Results |
|--------|------|---------|
| `Init(part)` | Finds the newest unit. Finishes an unfinished copy. Starts an empty log when the part has none | `noInit` for a part of capacity 0; `invalidParameter` for a geometry the log refuses; `dataCorrupted` when an unfinished unit has no complete unit to copy from |
| `Write(key, payload)` | Appends a record, reads it back, and compacts first when it does not fit | `invalidParameter` for a reserved key or a payload of 0 or more than `MaxPayload` bytes; `filled` when the live records and this one do not fit in one unit; `writeError` for a program or read-back failure |
| `Read(key, data, length)` | Scans the active unit and returns the latest valid record | `notFound` for an absent key; `outOfRange` when `data` is smaller, with `length` set |
| `Remove(key)` | Writes a tombstone, which is a record of length 0 | Like `Write` |
| `ForEach(callback)` | Calls `callback(key, payload)` once for each live key, with its latest value | |
| `Format()` | Erases every unit, and starts an empty log | `noInit` before the part was configured by `Init` |

Keys `0xFFF0` to `0xFFFF` are reserved. Any other key is valid.

## Layout

- Unit header, 8 bytes, or the write unit when it is larger: a magic byte, a format version, a 32-bit sequence number, and a CRC-16 of the first six bytes. It is written once, after the unit's erase.
- Record header, 8 bytes: key, length, CRC-16 over the key, the length and the payload, and the marker `0xA55A`. The payload follows, and the record is padded to the write unit.
- A unit whose copy is complete ends with a copy-complete record: the reserved key `0xFFF0`, length 0.

The CRC-16 is CRC-16/CCITT-FALSE from `Utilities/Checksum`.

## Recovery

`Init` finds the unit with the highest valid sequence number. If that unit ends with its copy-complete record it is the active one. If not, its copy did not finish, so `Init` erases it and copies again from the newest complete unit. A record whose CRC fails is skipped, and the scan goes on after it. A header that is neither erased nor a record of this format ends the scan of its unit, and the next write compacts first.

## Costs

These are for a record of payload `n` bytes, on a write unit `w`:

- **Bytes per record:** `8 + n`, padded up to a multiple of `w`. A remove is 8 bytes, padded.
- **Erases per byte written:** one unit erase per compaction. A compaction runs when the active unit has no room for the next record. Between two compactions the log takes about `(unit - header - copy-complete) / record` records, so the erases per byte written are about `record / (unit - header - copy-complete)`. A remove or a rewrite of a hot key costs the same as any other record.
- **Worst-case blocking time of a write that compacts:** one erase of an erase unit (on a single-bank part, every fetch from flash stalls for it), then one program and one read-back for each live record, and then the copy-complete record. A copy reads the header of each later record of the unit once for each live record, so its reads are quadratic in the record count of the unit. Each wait is bounded by the operation timeout of the log, 5 seconds per program or erase.
- **RAM:** no RAM per key. `Read` and `ForEach` scan the active unit, and the compaction scans the unit it copies from. Each call uses one record buffer on the stack, `MaxPayload + 8 + 15` bytes.
- **Code:** measured at -Os with the stub adapter of the size probe. `FlashLog<32>` over `InternalFlash` adds 3396 bytes of text on a Cortex-M4 and 3180 on a Cortex-M0+, and no static RAM, on top of the `InternalFlash` probe itself. The group log, [FlashGroupLog](FlashGroupLog.md#costs), adds more for its group writes.

## Single-bank flash

On a single-bank part an erase stalls every fetch from flash, interrupt handlers included, so a write that compacts stalls the core for the erase. Keep the writes off interrupt context. The log is thread context only.

## Rewrite rules

The log programs each write unit once after its erase, so it is correct under `RewriteRule::once` (G0, G4) and under `RewriteRule::clearBits` (NOR, F4) alike. It never programs over data it did not erase.
