# Flash log

An append-only store of records `(key, payload)` over the erase units of an `IRawFlash`. The latest committed record of a key wins, and a remove is a record of length 0. After a power cut at any byte, and a reboot that runs `Init`, each key reads its old value or its new one, never garbage. A group of records written by `WriteGroup` is all old or all new. It works on the MCU flash (`InternalFlash`) and on an external SPI NOR alike.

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

`FlashLog<MaxPayload, Groups = false>` takes the largest payload in bytes, 1 to 65535, and whether group writes are on. With `Groups` false, which is the default, the log writes and reads single records: `WriteGroup` is not offered, so a call to it fails to compile with `FlashLog: WriteGroup needs FlashLog<MaxPayload, true>`, and a record with the member marker reads as broken. With `Groups` true the log has `WriteGroup`, and it pays for the group code (see Costs). `FlashEeprom` uses `FlashLog<ChunkSize, true>`. The payload is not stored in RAM beyond one record buffer on the stack, of `MaxPayload + 8 + 15` bytes, so the bound sets the stack use of a call. The compile-time check refuses `MaxPayload` 0 or above 65535.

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
| `WriteGroup(count, source)` | Writes `count` records as one group. `source(index)` returns the key and payload of record `index`, and is called twice for each index, so it must return the same item both times | `invalidParameter` for a count of 0, a reserved key, or a payload that is empty or longer than `MaxPayload`; `filled` when the group does not fit in one unit, and then nothing is written; `writeError` for a program or read-back failure |
| `Read(key, data, length)` | Scans the active unit and returns the latest committed record | `notFound` for an absent key; `outOfRange` when `data` is smaller, with `length` set |
| `Remove(key)` | Writes a tombstone, which is a record of length 0 | Like `Write` |
| `ForEach(callback)` | Calls `callback(key, payload)` once for each live key, with its latest value | |
| `Format()` | Erases every unit, and starts an empty log | `noInit` before the part was configured by `Init` |

Keys `0xFFF0` to `0xFFFF` are reserved. Any other key is valid.

## Layout

- Unit header, 8 bytes, or the write unit when it is larger: a magic byte, a format version, a 32-bit sequence number, and a CRC-16 of the first six bytes. It is written once, after the unit's erase.
- Record header, 8 bytes: key, length, CRC-16 over the key, the length and the payload, and a marker. The payload follows, and the record is padded to the write unit.
  - The marker of the last record of a group, and of a single `Write`, is `0xA55A`. It commits the group.
  - The marker of every other record of a group is `0x5AA5`.
- A unit whose copy is complete ends with a copy-complete record: the reserved key `0xFFF0`, length 0.

The CRC-16 is CRC-16/CCITT-FALSE from `Utilities/Checksum`.

## Groups

`WriteGroup`, which only `FlashLog<MaxPayload, true>` offers, writes several records so that a power cut leaves all of them or none. The records but the last carry the member marker, and the last carries the commit marker. A reader takes a group's records only when its last record holds and none of them is damaged. Then:

- a power cut inside the group leaves it uncommitted, and no record of it is visible;
- a damaged record drops the whole group, including the records after its damaged one up to the commit;
- an uncommitted group at the end of the active unit makes the next write compact first, and a compaction copies only committed records, so the torn group is gone.

A group never spans a compaction. It goes into the active unit whole, or the log compacts first. If it still does not fit, nothing is written and the call returns `filled`. A group of one record is the bytes of a `Write`.

## Recovery

`Init` finds the unit with the highest valid sequence number. If that unit ends with its copy-complete record it is the active one. If not, its copy did not finish, so `Init` erases it and copies again from the newest complete unit. A record whose CRC fails drops its group. A header that is neither erased nor a record of this format ends the scan of its unit, and the next write compacts first.

## Costs

These are for a record of payload `n` bytes, on a write unit `w`:

- **Bytes per record:** `8 + n`, padded up to a multiple of `w`. A remove is 8 bytes, padded. A group costs the sum of its records, with no extra bytes for the commit.
- **Group room:** a group of records of `8 + n` bytes each fits in one unit only when its padded total is at most `FlashLog<MaxPayload>::UnitRoom(geometry)`, the unit less its header and copy-complete record. `RecordBytes(n, w)` gives the padded size of one record.
- **Erases per byte written:** one unit erase per compaction. A compaction runs when the active unit has no room for the next record. Between two compactions the log takes about `(unit - header - copy-complete) / record` records, so the erases per byte written are about `record / (unit - header - copy-complete)`. A remove or a rewrite of a hot key costs the same as any other record.
- **Worst-case blocking time of a write that compacts:** one erase of an erase unit (on a single-bank part, every fetch from flash stalls for it), then one program and one read-back for each live record, and then the copy-complete record. A copy reads the header of each later record of the unit once for each live record, so its reads are quadratic in the record count of the unit. Each wait is bounded by the operation timeout of the log, 5 seconds per program or erase.
- **RAM:** no RAM per key. `Read` and `ForEach` scan the active unit, and the compaction scans the unit it copies from. Each call uses one record buffer on the stack, `MaxPayload + 8 + 15` bytes.
- **Code:** measured at -Os with the stub adapter of the size probe. `FlashLog<32>` (groups off) over `InternalFlash` adds 3900 bytes of text on a Cortex-M4 and 3660 bytes on a Cortex-M0+, and `FlashLog<32, true>` adds 4168 and 3892, since its probe also calls `WriteGroup`. Both add no static RAM, on top of the `InternalFlash` probe itself. Before the groups were added the same probe measured 3396 and 3180 bytes. The groups-off log is still 504 and 480 bytes above that: the committed-group reader and the validate-then-write pass of the writer are shared by both settings, so the template option removes only the member branch and the marker choice.

## Single-bank flash

On a single-bank part an erase stalls every fetch from flash, interrupt handlers included, so a write that compacts stalls the core for the erase. Keep the writes off interrupt context. The log is thread context only.

## Rewrite rules

The log programs each write unit once after its erase, so it is correct under `RewriteRule::once` (G0, G4) and under `RewriteRule::clearBits` (NOR, F4) alike. It never programs over data it did not erase.
