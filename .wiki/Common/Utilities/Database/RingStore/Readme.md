# Ring Store

A store of fixed-size records on a raw flash region, in `Common/Utilities/Database/RingStore/`, namespace `RingStore`. It is the stage 1 of issue #171: a sensor's records go to a region of NOR flash, the region wraps, and the oldest records are dropped when the space is needed again. The store numbers each record by its position, which is unique and only grows; a record's time is an ordinary field of the record, and the store keeps no time of its own. The store is header-only, makes no heap allocation, and reports every failure as a `ResultStatus`.

The store is tested on a host against a model of the W25Q16JV, through the SPI NOR driver. It needs a part whose program unit is at least 32 bytes and divides the erase unit, and whose rewrite rule is `clearBits`. On the ESP32, an encrypted partition is refused, so the store runs on a plain partition of `PartitionFlashESP` only (see [PartitionFlash](../../../../Periphery/Adapter/Port/ESP32/Common/PartitionFlash.md)).

For larger store sectors, a 32 KB or 64 KB erase unit, the store takes a `SpiNorBlockView` in place of the part: each sector is then one block erase of the part. See [SpiNorBlockView](../../../Drivers/Memory/Nor/SpiNorBlockView.md).

## Table of Contents

- [Rules](#rules)
- [Files](#files)
- [Example](#example)
- [Format](#format)
- [Write Path](#write-path)
- [Erase Ahead](#erase-ahead)
- [Mount and Recovery](#mount-and-recovery)
- [Positions](#positions)
- [Find by Key](#find-by-key)
- [Read Path](#read-path)
- [Statistics](#statistics)
- [Limits](#limits)
- [Tests](#tests)
- [Size](#size)

## Rules

- **No heap.** The page buffer is an array of the template's `maxProgramBytes`, and the state is a few words.
- **Erase before write.** The store erases every sector before it programs it. The part does not check.
- **One program per program unit.** A program never crosses a page of the part. A slot that crosses a page is split at the page boundary.
- **Trivially copyable records.** `Record` must be trivially copyable and standard layout. A type that is not is a compile error, from the `StorableRecord` concept.

## Files

| File | Content |
|------|---------|
| `RingStore.h` | `RingStore::Store`, its `Cursor`, `Region`, `StoreCounts` and `StoreTiming` |
| `Format.h` | The sector header, the slot CRC and the erased test: the on-flash layout |

## Example

The record type is the application's. The store takes the raw flash of the part as an `IRawFlash&`, so the same code runs on any driver of that contract.

```cpp
#include <Drivers/Memory/RawFlash/IRawFlash.h>
#include <Utilities/Database/RingStore/RingStore.h>
#include <Utilities/DataTypes.h>

struct Sample {
	uint64 time;
	int16 gyro[3];
	int16 accel[3];
	uint8 heartRate;
	uint8 padding[3];
	int32 latitude;
	int32 longitude;
};

inline uint64 SampleTime(const Sample& sample) {
	return sample.time;
}

using SampleStore = RingStore::Store<Sample>;

// Writes one sample, and reads back every sample of the store from the first one at or after fromTime.
inline ResultStatus RecordAndReadBack(IRawFlash& flash, const Sample& sample, uint64 fromTime) {
	SampleStore store(flash, RingStore::Region{ 0, 64 });
	ResultStatus status = store.Mount();
	if (status != ResultStatus::ok) {
		return status;
	}

	status = store.Append(sample);
	if (status != ResultStatus::ok) {
		return status;
	}

	status = store.Flush();
	if (status != ResultStatus::ok) {
		return status;
	}

	SampleStore::Cursor cursor;
	status = store.Find<SampleTime>(fromTime, cursor);
	if (status != ResultStatus::ok) {
		return status;
	}

	Sample readBack {};
	while (cursor.Next(readBack) == ResultStatus::ok) {
	}

	return ResultStatus::ok;
}
```

## Format

The region is a run of erase units. Each erase unit is one sector of the store.

**Sector header, 32 bytes, at the start of the sector.** Every integer is little-endian. It is programmed when the sector is opened by its first record.

| Offset | Size | Field |
|-------:|-----:|-------|
| 0 | 4 | Magic `0x474C5252` ("RRLG" in the order of the bytes) |
| 4 | 2 | Format version, `2`. Version `1` is read too, see the version 1 paragraph below this table |
| 6 | 2 | Record size, `sizeof(Record)` |
| 8 | 4 | Sequence: 1 for the first sector ever opened, plus 1 for each sector opened after it, plus 1 for each damaged sector that `Mount` skipped after the newest sector. It is never reused |
| 12 | 8 | Zero. In version 1 it is the time of the sector's first record, which the store does not read |
| 20 | 4 | CRC-32 (ISO-HDLC) of bytes 0 to 19 |
| 24 | 8 | Zero padding |

**Slots, after the header.** A slot is the record's `sizeof(Record)` bytes, then the CRC-32 of those bytes in 4 little-endian bytes. The slot size is `sizeof(Record) + 4`. Slot `i` starts at `32 + i * slotSize`, and a slot never crosses a sector. A sector holds `(eraseSize - 32) / slotSize` slots, and the tail of the sector that does not fit a slot stays erased.

**Erased and torn slots.** A slot whose bytes are all `0xFF` is erased. A slot that is neither erased nor CRC-valid is torn: a program was cut off inside it. The slots of a sector are programmed in order, so the erased slots follow the used ones.

**The region is circular.** The sectors that hold records are the sequences from the tail (the oldest) to the head (the newest). When the head opens, the sector after it is erased if it holds the oldest records, and those records are dropped and counted. So at most `eraseUnitCount - 1` sectors hold records at any time, the head included.

**Sequence wrap is out of scope.** The sequence is 32 bits. The store does not handle its wrap at 2^32, which at one sector per second is about 136 years.

A header that is not blank and does not check out (a bad magic, a version that is neither 1 nor 2, a bad record size, a bad CRC, or sequence 0) is damaged. The store erases a damaged sector before it uses it.

**Format version 1.** The store before this change wrote version 1, which keeps the first record's time in bytes 12 to 19. The store reads a version 1 header as a version 2 one and ignores those bytes; the CRC still covers them. A ring can hold both: the store appends to a version 1 sector until it is full, and then opens version 2 sectors. The `ringstore` tool decodes both versions.

## Write Path

`Append` adds a record after the last one, at the position that `GetEndPosition()` gave before the call (see [Positions](#positions)). It refuses no record: the store keeps no time of its own, so a record's time may go back. A time is an ordinary field of the record, and [Find by Key](#find-by-key) searches by it when it is given a key function.

The record goes to a RAM page buffer of the part's `programSize` bytes (at most `maxProgramBytes`). A page is programmed when it is full, so one page of records is in RAM at most. Records that are in RAM are lost at a power cut. `Flush` programs the partial page and waits for the part to be ready. A record that `Flush` has returned for is on the part. Without `Flush`, at most one page of records (256 bytes on a 256-byte-page part, about seven 32-byte records) is lost at a power cut.

A flush of a partial page is a program of the bytes from the flush point. The next program continues from there, so every byte of the part is programmed once. This needs a part that can program a page more than once (`RewriteRule::clearBits`), see [Limits](#limits).

## Erase Ahead

When a sector is opened, the header is programmed, and then the erase of the sector after it starts, if that sector is not blank. The erase runs while the head fills. The next program or read waits for the erase, as the part cannot program or read while it erases, and that wait is erase time (`eraseMs`). A sector erase is 45 ms typical on a W25Q128JV, and a sector fills in about 1.1 s at 10 records a second, so the erase is done before the next sector opens.

`Poll(timeoutMs)` lets an application finish the erase in flight. It returns `timeout` while the erase runs, and `ok` once it has ended. `SetEraseAhead(false)` turns the erase ahead off: the erase then waits at the open of the sector it is for.

The erase ahead is the one place where records are dropped early. When the store is full, the tail's records are dropped when the head opens, not when the head fills. The oldest sector is then no longer kept while the head is still empty.

## Mount and Recovery

`Mount` reads the header of every sector, and it erases nothing.

- The head is the valid sector with the highest sequence.
- The tail is the oldest sector of the run of valid sectors that ends at the head. Going back from the head, the sequences fall, and a fall of more than the region's erase unit count ends the run.
- The sectors right after the newest one are counted. Each damaged sector of that run takes one sequence, so the next sector opened takes the sequence after the last of them, and the positions of the damaged sectors are never numbered again (see [Positions](#positions)).
- The head's end is found by a binary search for the first erased slot. Then the slots before it are checked from the end back: a torn last slot ends the store before it. The head then takes no more slots, and the next `Append` opens a fresh sector, so the torn slot is never programmed again.
- A head with no valid slot (a power cut after its header) takes the next record in place.
- The next position is the one after the last valid slot of the head, or the first slot of the next sector when the head is closed (see [Positions](#positions)).

`Format` erases every sector of the region and starts the sequence again at 1, so the positions start again at 0.

## Positions

Each record has a position: a number that the store gives it, unique and increasing for the life of the region. A sector's header sequence is 1 for the first sector ever opened and goes up for each sector opened after it, so the position is `(sequence - 1) × slotsPerSector + slot`. The position of a record does not change when the ring wraps or the store is mounted again.

The rule is that a position never names two different records over the life of the region. The store keeps it this way:

- A damaged sector right after the newest sector takes a sequence of its own, since it may have had records with positions. A torn header write (the sector had no records) or a header that a bit flip damaged both count. Each damaged sector of that run takes one sequence, so the next sector opened is past all of them and its positions are not reused. The positions of the damaged sectors are skipped.
- A record lost by a power cut before its `Flush` returned was never durable. It has no position on the part, so the next record may be given its position. This is the one reuse the store allows, and it is not a second record at a position: the first record was never kept.

- `GetEndPosition()` is the position the next `Append` gets. It is 0 before the first record, and after a `Format`.
- `GetOldestPosition()` is the position of the first slot of the oldest sector. It is the oldest record's position unless that slot is torn or damaged. It reads nothing from the flash. An empty store gives `GetEndPosition()`.
- `Seek(position, cursor)` sets the cursor to the record at `position`, and returns `ok`. A position below `GetOldestPosition()`, at or past `GetEndPosition()`, or with no valid record at or after it, returns `outOfRange`, and the cursor is unchanged. A position inside the range that has no valid record there, a skipped slot or a damaged one with a record after it, sets the cursor to the next valid record, and returns `ok`.
- `Cursor::GetPosition()` is the position of the record that `Next` reads next. After a `Next` that returns `ok`, the record's own position is `GetPosition() - 1`. A cursor that `Find` or `Seek` has not set gives 0.

```cpp
#include <Utilities/Database/RingStore/RingStore.h>
#include <Utilities/DataTypes.h>

struct Sample {
	uint64 time;
};

using SampleStore = RingStore::Store<Sample>;

// Sets the cursor to the record a download stopped at. False when the ring has dropped that position, or the store has not reached it.
inline bool ResumeAt(SampleStore& store, uint64 resumeFrom, SampleStore::Cursor& cursor) {
	return store.Seek(resumeFrom, cursor) == ResultStatus::ok;
}
```

While nothing is lost, the positions are dense: the record of script number `n` has position `n`. They skip where a sector is closed early or a slot is damaged:

- A torn slot that `Mount` finds ends the head, and the next `Append` opens a fresh sector. The positions from the torn slot to the end of that sector are skipped: no record is numbered there.
- A damaged slot in the middle of a sector keeps its position. `Next` returns `invalidData` for it, and `Seek` passes it.

The exceptions to "never reused" are in [Limits](#limits).

## Find by Key

`Find<keyOf>(key, cursor)` sets the cursor to the first record whose key is at or after `key`. `keyOf` is a function of the form `Key (*)(const Record&)`, for example the record's time, and the key type is the type it returns. `Find` is a member template: a store that never calls it does not compile the search.

```cpp
#include <Utilities/Database/RingStore/RingStore.h>
#include <Utilities/DataTypes.h>

struct Sample {
	uint64 time;
};

inline uint64 SampleTime(const Sample& sample) {
	return sample.time;
}

using SampleStore = RingStore::Store<Sample>;

inline ResultStatus FindFrom(SampleStore& store, uint64 fromTime, SampleStore::Cursor& cursor) {
	return store.Find<SampleTime>(fromTime, cursor);
}
```

The search is a binary search over the sectors by the key of each sector's first record, and then a binary search over the slots of one sector, which gives a lower bound. The keys must not decrease from one record to the next for the result to be exact: then it is the first record at or after the key, and a run of equal keys gives the first record of the run. A key that decreases somewhere, for example a clock that was moved back, gives a lower bound inside one of the non-decreasing runs, which can be before or after the first record at or after the key. For the exact answer on such a store, `Seek` to `GetOldestPosition()` and `Next` read forward, comparing each record's key. A sector whose first slot is torn or erased has no key for the search, and the search takes that sector as at or after the key; the walk that follows still lands on the next valid record.

A key after the last record, and an empty store, give a cursor at the end: `Next` then returns `notFound`.

## Read Path

A cursor reads what `Append` has accepted, flushed or not. The head's slots that are still in the RAM page buffer (see [Write Path](#write-path)) are read from there, and the rest of each slot from the part. A slot that straddles the start of the buffer is read partly from each. `Seek`, `Find` and the cursor read the head the same way, and so does `ReadSectorRaw`. Mount reads the part only, because its buffer is empty.

`Cursor::Next(record)` returns:

- `ok` with the record, and moves past it;
- `notFound` at the end of the store;
- `invalidData` for a slot whose CRC is bad (a torn slot). The cursor has moved past it, and the count of skipped slots is in `Counts().recordsInvalid`.

`SectorCount()` is the number of sectors in the store, and `ReadSectorRaw(sequenceIndex, sector)` reads one whole sector, by its place in the store from the oldest, for a download that another program decodes with the layout above. `sector` must be `eraseSize` bytes.

`GetSectorOfPosition(position, place)` gives the sector that holds a position: its erase unit in the region (`place.index`), its sequence, and the number of sectors from it to the head, both included (`place.sectorsThroughHead`). A position in a run of skipped sequences gives the next sector, as `Seek` does. A position below `GetOldestPosition()`, or at or past `GetEndPosition()`, is `outOfRange`, and `place` is unchanged. The sectors from `place.index` on are contiguous in the region and wrap at its last erase unit, so a download reads them as one run or two. `GetSlotsPerSector()` is the number of records a sector holds.

## Statistics

`StoreCounts` is always kept: the records appended, the records dropped, the records a cursor skipped for a bad CRC, the programs issued, and the sectors erased. `Counts()` returns it.

The timing is compiled in with the third template argument, `withStatistics = true`. Then `SetClock(StoreClock)` sets the clock, a function returning milliseconds (for example `System::GetMs`), and `Timing()` returns the time in:

- `busyWaitMs`: the store's waits for a program to end: `Flush`, and the wait for the page program of a sector open;
- `eraseMs`: the erase calls, and every wait for an erase to end: the wait before a program or a read while an erase is in flight (once per erase), the wait for the erase when a sector opens (erase-ahead on or off), and `Poll`, which only waits while an erase is in flight;
- `programMs` and `readMs`: the calls, including the wait the driver makes for a program to end before its command;
- `checksumMs`: the record CRCs.

Without the option, neither `SetClock` nor `Timing` compiles, and the store makes no wait of its own for an erase: the driver's wait in each call does it, as it always did. The program, read and erase commands and their order are the same in both builds. The probes of [Size](#size) show the cost of the option.

## Limits

- **Sequence wrap at 2^32** is out of scope (see [Format](#format)).
- **A power cut can give a position again.** A record that a cut lost before its `Flush` returned is not on the part, so `Mount` does not see it, and the next record gets its position. A record that `Flush` has returned keeps its position through a cut.
- **A region with no valid header restarts its positions.** `Mount` finds no sequence to continue from when every sector header is damaged or blank, so the first sector opened is sequence 1. A damaged sector right after a valid newest sector is counted (see [Positions](#positions)); a region whose every header is damaged has no such sector to count. This needs every header of the region to be corrupted, which a single bit flip does not do.
- **`GetOldestPosition` reads nothing.** It is the first slot of the oldest sector. When that slot is torn, `Seek` passes it, and when no valid record follows, `Seek` gives `outOfRange` for every position.
- **A part that is not `clearBits` is refused.** A part whose `RewriteRule` is `once` (the G0 and G4 flash) or whose `writeUnit` is not 1 is `notSupported` at `Mount`, because a flush of a partial page programs a unit twice. An encrypted ESP32 partition (`writeUnit` 16, `once`) is such a part (see [PartitionFlash](../../../../Periphery/Adapter/Port/ESP32/Common/PartitionFlash.md)).
- **A program unit above `maxProgramBytes`** is `notSupported`, and so is a sector too small for one slot.
- **The region must lie below 4 GiB**, because the raw addresses are 32-bit.
- **The blank test reads the header only.** A sector whose 32 header bytes read blank is used without an erase. A power cut in the middle of an erase can leave the header blank and the body not. The records programmed there then read back as torn, and their CRCs refuse them. The store does not detect this case at open.
- **An all-`0xFF` slot is erased.** A record whose bytes are all `0xFF` with a CRC of `0xFFFFFFFF` cannot be told from an erased slot. Its chance is 2^-32 for a random record.
- **Record bytes include padding.** A record's padding bytes are part of the record, so they are written and CRC-checked as they are in memory.
- **A simulated clock counts only the waits.** The CPU time of a CRC or a copy is zero on the simulated clock, so `checksumMs` reads zero on a host.

## Tests

The tests are in `Common/Utilities/Database/RingStore/.test/`, label `RingStore`. They run on a W25Q16JV model behind the SPI NOR driver, with the simulated clock of `VhalSim`.

| Test | Covers |
|------|--------|
| `TestRingStoreFormat` | The header bytes of version 2 against hand-written bytes and the reference CRC, a version 1 header read, the refusals of the header (a version 3 one too), the erased rule, the concept and the slot arithmetic |
| `TestRingStoreWrite` | Append and read back, `Find` at, before, between and after the records, a decreasing time accepted, the page split of a slot, the wrap-around with the dropped records counted, the raw sector reads, `Poll`, and `Format` |
| `TestRingStoreRecovery` | `Mount` after a clean `Flush`; a power cut before each write command of a short run, and inside the program of each one; a torn slot; a damaged header |
| `TestRingStorePositions` | Positions dense across the wrap and after a `Mount`; positions after a power cut at every write command; `Seek` at the oldest, the newest, the end, below the oldest after the wrap, and past the end; a damaged slot passed by `Seek`; a range skipped after a torn slot; `Format`; a bit-flipped newest header, with no position read before the flip naming another record; two damaged sectors after the newest, skipping two sequences; a torn header at every byte of every write of the script |
| `TestRingStoreKeySearch` | `Find<keyOf>` against the lower bound over runs of equal keys after the wrap; a key of another type; an empty store and a key past the end; one backward step in the time, with the exact answer from `Seek` and `Next` |
| `TestRingStoreVersion1` | A version 1 sector, written by the store before this change and kept as a fixture: read, appended to across version 2 sectors, and read with `Seek` across the boundary |
| `TestRingStorePendingRead` | The cursor and `Find` read the head's records still in the page buffer: a slot straddling a page, a slot wholly in RAM, a run ending on a page boundary, each before and after `Flush`; a cursor continued after more appends |
| `TestRingStoreTiming` | The timing of a small script by hand, the erase-ahead overlap over 1 MB of records, paced and back to back, and the erase wait of a wrapped store with the erase-ahead on and off |

The power-cut sweep cuts the power before every write command of the script, and inside the program of each one at 3 byte counts. After each cut the store mounts, the records it reads are a prefix of the script that holds every record a `Flush` returned, and the store takes new records.

## Size

`Size.cmake` measures the store on a Cortex-M4 and a Cortex-M0+ at `-Os`, each probe minus a baseline with the same flash and no store. The probes keep the store in a static object, so the RAM is the object's own.

| Case | M4 text | M4 RAM | M0+ text | M0+ RAM |
|---|---:|---:|---:|---:|
| Store, no statistics | 4396 | 396 | 4840 | 396 |
| Store with statistics | 4888 | 452 | 5384 | 452 |
