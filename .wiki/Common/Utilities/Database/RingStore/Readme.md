# Ring Store

A store of fixed-size, time-stamped records on a raw flash region, in `Common/Utilities/Database/RingStore/`, namespace `RingStore`. It is the stage 1 of issue #171: a sensor's records go to a region of NOR flash, the region wraps, and the oldest records are dropped when the space is needed again. The store is header-only, makes no heap allocation, and reports every failure as a `ResultStatus`.

The store is tested on a host against a model of the W25Q16JV, through the SPI NOR driver. It needs a part whose program unit is at least 32 bytes and divides the erase unit, and whose rewrite rule is `clearBits`.

For larger store sectors, a 32 KB or 64 KB erase unit, the store takes a `SpiNorBlockView` in place of the part: each sector is then one block erase of the part. See [SpiNorBlockView](../../../Drivers/Memory/Nor/SpiNorBlockView.md).

## Table of Contents

- [Rules](#rules)
- [Files](#files)
- [Example](#example)
- [Format](#format)
- [Write Path](#write-path)
- [Erase Ahead](#erase-ahead)
- [Mount and Recovery](#mount-and-recovery)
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

using SampleStore = RingStore::Store<Sample, SampleTime>;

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
	status = store.Find(fromTime, cursor);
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
| 4 | 2 | Format version, `1` |
| 6 | 2 | Record size, `sizeof(Record)` |
| 8 | 4 | Sequence: 1 for the first sector ever opened, plus 1 for each sector opened after it. It is never reused |
| 12 | 8 | Time of the sector's first record |
| 20 | 4 | CRC-32 (ISO-HDLC) of bytes 0 to 19 |
| 24 | 8 | Zero padding |

**Slots, after the header.** A slot is the record's `sizeof(Record)` bytes, then the CRC-32 of those bytes in 4 little-endian bytes. The slot size is `sizeof(Record) + 4`. Slot `i` starts at `32 + i * slotSize`, and a slot never crosses a sector. A sector holds `(eraseSize - 32) / slotSize` slots, and the tail of the sector that does not fit a slot stays erased.

**Erased and torn slots.** A slot whose bytes are all `0xFF` is erased. A slot that is neither erased nor CRC-valid is torn: a program was cut off inside it. The slots of a sector are programmed in order, so the erased slots follow the used ones.

**The region is circular.** The sectors that hold records are the sequences from the tail (the oldest) to the head (the newest). When the head opens, the sector after it is erased if it holds the oldest records, and those records are dropped and counted. So at most `eraseUnitCount - 1` sectors hold records at any time, the head included.

**Sequence wrap is out of scope.** The sequence is 32 bits. The store does not handle its wrap at 2^32, which at one sector per second is about 136 years.

A header that is not blank and does not check out (a bad magic, a bad version, a bad record size, a bad CRC, or sequence 0) is damaged. The store erases a damaged sector before it uses it.

## Write Path

`Append` adds a record after the last one. It refuses a time earlier than the previous record's with `invalidParameter`, and equal times are allowed.

The record goes to a RAM page buffer of the part's `programSize` bytes (at most `maxProgramBytes`). A page is programmed when it is full, so one page of records is in RAM at most. Records that are in RAM are lost at a power cut. `Flush` programs the partial page and waits for the part to be ready. A record that `Flush` has returned for is on the part. Without `Flush`, at most one page of records (256 bytes on a 256-byte-page part, about seven 32-byte records) is lost at a power cut.

A flush of a partial page is a program of the bytes from the flush point. The next program continues from there, so every byte of the part is programmed once. This needs a part that can program a page more than once (`RewriteRule::clearBits`), see [Limits](#limits).

## Erase Ahead

When a sector is opened, the header is programmed, and then the erase of the sector after it starts, if that sector is not blank. The erase runs while the head fills. The next program or read waits for the erase, as the part cannot program or read while it erases, and that wait is erase time (`eraseMs`). A sector erase is 45 ms typical on a W25Q128JV, and a sector fills in about 1.1 s at 10 records a second, so the erase is done before the next sector opens.

`Poll(timeoutMs)` lets an application finish the erase in flight. It returns `timeout` while the erase runs, and `ok` once it has ended. `SetEraseAhead(false)` turns the erase ahead off: the erase then waits at the open of the sector it is for.

The erase ahead is the one place where records are dropped early. When the store is full, the tail's records are dropped when the head opens, not when the head fills. The oldest sector is then no longer kept while the head is still empty.

## Mount and Recovery

`Mount` reads the header of every sector, and it erases nothing.

- The head is the valid sector with the highest sequence.
- The tail is the oldest sector of the unbroken run of sequences that ends at the head. A valid sector behind a gap, for example behind a damaged sector, is not in the store.
- The head's end is found by a binary search for the first erased slot. Then the slots before it are checked from the end back: a torn last slot ends the store before it. The head then takes no more slots, and the next `Append` opens a fresh sector, so the torn slot is never programmed again.
- A head with no valid slot (a power cut after its header) takes the next record in place.
- The last time is the time of the last valid record, so an `Append` earlier than it is refused after a Mount.

`Format` erases every sector of the region and starts the sequence again at 1.

## Read Path

`Find(fromTime, cursor)` sets a cursor to the first record whose time is at or after `fromTime`. It is a binary search over the sectors by their first times, then over the slots of the sector. An empty store gives a cursor at the end.

A cursor reads what `Append` has accepted, flushed or not. The head's slots that are still in the RAM page buffer (see [Write Path](#write-path)) are read from there, and the rest of each slot from the part. A slot that straddles the start of the buffer is read partly from each. `Find` and the cursor read the head the same way, and so does `ReadSectorRaw`. Mount reads the part only, because its buffer is empty.

`Cursor::Next(record)` returns:

- `ok` with the record, and moves past it;
- `notFound` at the end of the store;
- `invalidData` for a slot whose CRC is bad (a torn slot). The cursor has moved past it, and the count of skipped slots is in `Counts().recordsInvalid`.

`SectorCount()` is the number of sectors in the store, and `ReadSectorRaw(sequenceIndex, sector)` reads one whole sector, by its place in the store from the oldest, for a download that another program decodes with the layout above. `sector` must be `eraseSize` bytes.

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
- **A part that is not `clearBits` is refused.** A part whose `RewriteRule` is `once` (the G0 and G4 flash) or whose `writeUnit` is not 1 is `notSupported` at `Mount`, because a flush of a partial page programs a unit twice.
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
| `TestRingStoreFormat` | The header bytes against hand-written bytes and the reference CRC, the refusals of the header, the erased rule, the concept and the slot arithmetic |
| `TestRingStoreWrite` | Append and read back, `Find` at, before, between and after the records, the decreasing-time refusal, the page split of a slot, the wrap-around with the dropped records counted, the raw sector reads, `Poll`, and `Format` |
| `TestRingStoreRecovery` | `Mount` after a clean `Flush`; a power cut before each write command of a short run, and inside the program of each one; a torn slot; a damaged header |
| `TestRingStorePendingRead` | The cursor and `Find` read the head's records still in the page buffer: a slot straddling a page, a slot wholly in RAM, a run ending on a page boundary, each before and after `Flush`; a cursor continued after more appends |
| `TestRingStoreTiming` | The timing of a small script by hand, the erase-ahead overlap over 1 MB of records, paced and back to back, and the erase wait of a wrapped store with the erase-ahead on and off |

The power-cut sweep cuts the power before every write command of the script, and inside the program of each one at 3 byte counts. After each cut the store mounts, the records it reads are a prefix of the script that holds every record a `Flush` returned, and the store takes new records.

## Size

`Size.cmake` measures the store on a Cortex-M4 and a Cortex-M0+ at `-Os`, each probe minus a baseline with the same flash and no store. The probes keep the store in a static object, so the RAM is the object's own.

| Case | M4 text | M4 RAM | M0+ text | M0+ RAM |
|---|---:|---:|---:|---:|
| Store, no statistics | 3988 | 404 | 4540 | 404 |
| Store with statistics | 4460 | 460 | 5112 | 460 |
