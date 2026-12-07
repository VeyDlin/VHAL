# Flash group log

The [flash log](README.md) with group writes. `FlashGroupLog<MaxPayload>` has the same operations as `FlashLog`, and `WriteGroup` writes several records so that after a power cut either all of them or none is visible. `FlashEeprom` writes each of its writes as one group, so it uses this class. It works on the MCU flash (`InternalFlash`) and on an external SPI NOR alike.

Header:

- `#include <Drivers/Memory/FlashLog/FlashGroupLog.h>`

```cpp
#include <Drivers/Memory/FlashLog/FlashGroupLog.h>
#include <Drivers/Memory/RawFlash/IRawFlash.h>
#include <array>

void UseGroupLog(IRawFlash& part) {
	FlashGroupLog<32> log;
	std::array<uint8, 4> first = {1, 2, 3, 4};
	std::array<uint8, 4> second = {5, 6, 7, 8};
	std::array<uint8, 32> buffer{};
	uint32 length = 0;

	if (log.Init(part) != ResultStatus::ok) {
		return;
	}

	auto source = [&first, &second](uint32 index) -> FlashGroupLog<32>::GroupItem {
		FlashGroupLog<32>::GroupItem item;
		item.key = static_cast<uint16>(7 + index);
		item.payload = std::span<const uint8>(index == 0 ? first : second);
		return item;
	};
	log.WriteGroup(2, source);
	log.Read(8, std::span<uint8>(buffer), length);
}
```

## Template parameter

`FlashGroupLog<MaxPayload>` takes the largest payload in bytes, 1 to 65535. The compile-time check refuses `MaxPayload` 0 or above 65535. The payload is not stored in RAM beyond one record buffer on the stack, of `MaxPayload + 8 + 15` bytes, so the bound sets the stack use of a call.

A region belongs to one class. `FlashGroupLog` and `FlashLog` share the unit and record format, but a group's member record has the member marker, which a plain `FlashLog` reads as broken. Use one class for the whole region.

## Operations

| Method | Does | Results |
|--------|------|---------|
| `Init(part)` | Finds the newest unit. Finishes an unfinished copy. Starts an empty log when the part has none | `noInit` for a part of capacity 0; `invalidParameter` for a geometry the log refuses; `dataCorrupted` when an unfinished unit has no complete unit to copy from |
| `Write(key, payload)` | Writes a group of one record, reads it back, and compacts first when it does not fit | `invalidParameter` for a reserved key or a payload of 0 or more than `MaxPayload` bytes; `filled` when the live records and this one do not fit in one unit; `writeError` for a program or read-back failure |
| `WriteGroup(count, source)` | Writes `count` records as one group. `source(index)` returns the key and payload of record `index`, and is called twice for each index, so it must return the same item both times | `invalidParameter` for a count of 0, a reserved key, or a payload that is empty or longer than `MaxPayload`; `filled` when the group does not fit in one unit, and then nothing is written; `writeError` for a program or read-back failure |
| `Read(key, data, length)` | Scans the active unit and returns the latest committed record | `notFound` for an absent key; `outOfRange` when `data` is smaller, with `length` set |
| `Remove(key)` | Writes a tombstone, which is a record of length 0 | Like `Write` |
| `ForEach(callback)` | Calls `callback(key, payload)` once for each live key, with its latest value | |
| `Format()` | Erases every unit, and starts an empty log | `noInit` before the part was configured by `Init` |

Keys `0xFFF0` to `0xFFFF` are reserved. Any other key is valid.

## Layout

The unit header and the record header are those of the [flash log](README.md#layout), and the record marker is:

- `0xA55A` for the last record of a group, and for a single `Write`. It commits the group.
- `0x5AA5` for every other record of a group, the member marker.

## Groups

`WriteGroup` writes several records so that a power cut leaves all of them or none. The records but the last carry the member marker, and the last carries the commit marker. A reader takes a group's records only when its last record holds and none of them is damaged. Then:

- a power cut inside the group leaves it uncommitted, and no record of it is visible;
- a damaged record drops the whole group, including the records after its damaged one up to the commit;
- an uncommitted group at the end of the active unit makes the next write compact first, and a compaction copies only committed records, so the torn group is gone.

A group never spans a compaction. It goes into the active unit whole, or the log compacts first. If it still does not fit, nothing is written and the call returns `filled`. A group of one record is the bytes of a `Write`.

## Recovery

`Init` finds the unit with the highest valid sequence number. If that unit ends with its copy-complete record it is the active one. If not, its copy did not finish, so `Init` erases it and copies again from the newest complete unit. A record whose CRC fails drops its group. A header that is neither erased nor a record of this format ends the scan of its unit, and the next write compacts first.

## Costs

These are for a record of payload `n` bytes, on a write unit `w`. The per-record costs are those of the [flash log](README.md#costs).

- **Bytes per record:** `8 + n`, padded up to a multiple of `w`. A group costs the sum of its records, with no extra bytes for the commit.
- **Group room:** a group of records of `8 + n` bytes each fits in one unit only when its padded total is at most `FlashGroupLog<MaxPayload>::UnitRoom(geometry)`, the unit less its header and copy-complete record. `RecordBytes(n, w)` gives the padded size of one record.
- **Code:** measured at -Os with the stub adapter of the size probe, over `InternalFlash`. `FlashGroupLog<32>` with `WriteGroup` called adds 4168 bytes of text on a Cortex-M4 and 3896 on a Cortex-M0+. The plain [flash log](README.md#costs) of the same payload adds 3396 and 3188, so the groups cost 772 and 708 bytes more. Both add no static RAM, on top of the `InternalFlash` probe itself.

The other costs, the erases per byte written, the blocking time of a write that compacts and the RAM, are those of the [flash log](README.md#costs).

## Single-bank flash

See the [flash log](README.md#single-bank-flash). The group log is thread context only, like the plain log.

## Rewrite rules

See the [flash log](README.md#rewrite-rules). The group log programs each write unit once after its erase, as the plain log does.
