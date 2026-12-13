# Key-value store

A key-value store with group writes. `KeyValueStore<MaxPayload, Key>` has `Init`, `Write`, `Read`, `Remove`, `ForEach` and `Format`, and `WriteGroup` writes several records so that after a power cut either all of them or none is visible. `Key` is `uint16` by default, and can be `uint8` or `uint32`. `FlashEeprom` writes each of its writes as one group, so it uses this class. It works on the MCU flash (`InternalFlash`) and on an external SPI NOR alike.

Header:

- `#include <Utilities/Database/KeyValueStore/KeyValueStore.h>`

```cpp
#include <Utilities/Database/KeyValueStore/KeyValueStore.h>
#include <Drivers/Memory/RawFlash/IRawFlash.h>
#include <array>

void UseGroupStore(IRawFlash& part) {
	KeyValueStore<32> store;
	std::array<uint8, 4> first = {1, 2, 3, 4};
	std::array<uint8, 4> second = {5, 6, 7, 8};
	std::array<uint8, 32> buffer{};
	uint32 length = 0;

	if (store.Init(part) != ResultStatus::ok) {
		return;
	}

	auto source = [&first, &second](uint32 index) -> KeyValueStore<32>::GroupItem {
		KeyValueStore<32>::GroupItem item;
		item.key = static_cast<uint16>(7 + index);
		item.payload = std::span<const uint8>(index == 0 ? first : second);
		return item;
	};
	store.WriteGroup(2, source);
	store.Read(8, std::span<uint8>(buffer), length);
}
```

## Template parameter

`KeyValueStore<MaxPayload, Key>` takes the largest payload in bytes, 1 to 65535, and the type of a key. The compile-time check refuses `MaxPayload` 0 or above 65535. The payload is not stored in RAM beyond one record buffer on the stack, of `sizeof(Key) + 6 + MaxPayload + 15` bytes (23 + `MaxPayload` for the default `uint16`), so the bound sets the stack use of a call.

`Key` is `uint8`, `uint16` (the default) or `uint32`. Any other type is refused with a static_assert. The key width sets the key field of the record header, so it is part of the on-flash format: a region written with one width is read with the same width. `KeyValueStore<MaxPayload>` is `KeyValueStore<MaxPayload, uint16>`, and its bytes are those of the code before the key width parameter. `KeyType` is the type of a key of the store, and the key arguments and the `GroupItem::key` field use it.

The usable keys of a store are the keys below the reserved ones: 240 for `uint8` (keys 0 to 0xEF), 65520 for `uint16` (keys 0 to 0xFFEF), and 4294967280 for `uint32` (keys 0 to 0xFFFFFFEF). A `uint32` store holds keys above 65535.

A region belongs to one class. A group's member record has the member marker, so a region written by `WriteGroup` is for `KeyValueStore` only. Use one class for the whole region.

## Operations

| Method | Does | Results |
|--------|------|---------|
| `Init(part)` | Finds the newest unit. Finishes an unfinished copy. Starts an empty store when the part has none | `noInit` for a part of capacity 0; `invalidParameter` for a geometry the store refuses; `dataCorrupted` when an unfinished unit has no complete unit to copy from |
| `Write(key, payload)` | Writes a group of one record, reads it back, and compacts first when it does not fit | `invalidParameter` for a reserved key or a payload of 0 or more than `MaxPayload` bytes; `filled` when the live records and this one do not fit in one unit; `writeError` for a program or read-back failure |
| `WriteGroup(count, source)` | Writes `count` records as one group. `source(index)` returns the key and payload of record `index`, and is called twice for each index, so it must return the same item both times | `invalidParameter` for a count of 0, a reserved key, or a payload that is empty or longer than `MaxPayload`; `filled` when the group does not fit in one unit, and then nothing is written; `writeError` for a program or read-back failure |
| `Read(key, data, length)` | Scans the active unit and returns the latest committed record | `notFound` for an absent key; `outOfRange` when `data` is smaller, with `length` set |
| `Remove(key)` | Writes a tombstone, which is a record of length 0 | Like `Write` |
| `ForEach(callback)` | Calls `callback(key, payload)` once for each live key, with its latest value | |
| `Format()` | Erases every unit, and starts an empty store | `noInit` before the part was configured by `Init` |

The 16 largest keys of the width are reserved: from `FirstReservedKey`, which is `std::numeric_limits<Key>::max() - 15`, up to the largest value of `Key`. `Write`, `WriteGroup`, `Read` and `Remove` refuse them with `invalidParameter`. `FirstReservedKey` is the copy-complete key, which the store writes to end a unit.

| `Key` | `FirstReservedKey` (copy-complete) | Reserved keys | Usable keys |
|-------|------------------------------------|---------------|-------------|
| `uint8` | `0xF0` | `0xF0` to `0xFF` | 240 (`0x00` to `0xEF`) |
| `uint16` (default) | `0xFFF0` | `0xFFF0` to `0xFFFF` | 65520 (`0x0000` to `0xFFEF`) |
| `uint32` | `0xFFFFFFF0` | `0xFFFFFFF0` to `0xFFFFFFFF` | 4294967280 (`0x00000000` to `0xFFFFFFEF`) |

The default `uint16` gives `0xFFF0`, as the store always has, so its bytes and the `FlashEeprom` bound (`FirstReservedKey`, 65520 chunks) are unchanged.

## Layout

The unit header and the record header are those of the the plain store, and the record marker is:

- `0xA55A` for the last record of a group, and for a single `Write`. It commits the group.
- `0x5AA5` for every other record of a group, the member marker.

The record header is `sizeof(Key) + 6` bytes, and its fields are read and written byte by byte, little-endian, so no field is loaded as a wider word and a key field at any offset is safe on a Cortex-M0+. The header of each width, with the offsets in bytes from the start of the record:

| Field | `uint8` | `uint16` (default) | `uint32` |
|-------|---------|--------------------|----------|
| Key | 0 (1 byte) | 0 to 1 | 0 to 3 |
| Length, 16-bit | 1 to 2 | 2 to 3 | 4 to 5 |
| CRC-16 of the key, the length and the payload | 3 to 4 | 4 to 5 | 6 to 7 |
| Marker, 16-bit | 5 to 6 | 6 to 7 | 8 to 9 |
| Payload | from 7 | from 8 | from 10 |
| Header bytes | 7 | 8 | 10 |

The CRC covers the key, the length and the payload. The payload follows the header, and the record is padded to the write unit. The unit header, of 8 bytes, does not depend on the key width.

## Groups

`WriteGroup` writes several records so that a power cut leaves all of them or none. The records but the last carry the member marker, and the last carries the commit marker. A reader takes a group's records only when its last record holds and none of them is damaged. Then:

- a power cut inside the group leaves it uncommitted, and no record of it is visible;
- a damaged record drops the whole group, including the records after its damaged one up to the commit;
- an uncommitted group at the end of the active unit makes the next write compact first, and a compaction copies only committed records, so the torn group is gone.

A group never spans a compaction. It goes into the active unit whole, or the store compacts first. If it still does not fit, nothing is written and the call returns `filled`. A group of one record is the bytes of a `Write`.

## Recovery

`Init` finds the unit with the highest valid sequence number. If that unit ends with its copy-complete record it is the active one. If not, its copy did not finish, so `Init` erases it and copies again from the newest complete unit. A record whose CRC fails drops its group. A header that is neither erased nor a record of this format ends the scan of its unit, and the next write compacts first.

## Costs

These are for a record of payload `n` bytes, on a write unit `w`. The per-record costs are those of the the plain store.

- **Bytes per record:** `sizeof(Key) + 6 + n`, padded up to a multiple of `w`: 8 + `n` for the default `uint16`, 7 + `n` for `uint8`, and 10 + `n` for `uint32`. A group costs the sum of its records, with no extra bytes for the commit.
- **Group room:** a group of records of `sizeof(Key) + 6 + n` bytes each fits in one unit only when its padded total is at most `KeyValueStore<MaxPayload, Key>::UnitRoom(geometry)`, the unit less its header and copy-complete record. `RecordBytes(n, w)` gives the padded size of one record of the store's key width.
- **Code:** measured at -Os with the stub adapter of the size probe, over `InternalFlash`. `KeyValueStore<32>` with `WriteGroup` called adds 4168 bytes of text on a Cortex-M4 and 3896 on a Cortex-M0+. `KeyValueStore<32, uint8>` adds 4164 and 3864, and `KeyValueStore<32, uint32>` adds 4172 and 3888. The plain the plain store of the same payload adds 3396 and 3188, so the groups cost 772 and 708 bytes more. None of them adds static RAM, on top of the `InternalFlash` probe itself.

The other costs, the erases per byte written, the blocking time of a write that compacts and the RAM, are those of the the plain store.

## Single-bank flash

See the the plain store. The group store is thread context only, like the plain store.

## Rewrite rules

See the the plain store. The group store programs each write unit once after its erase, as the plain store does.
