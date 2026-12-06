# Flash EEPROM

A byte-addressed EEPROM emulated over the [flash log](../FlashLog/README.md) on an `IRawFlash`. It is for the parts with no EEPROM of their own, such as the internal flash of the F4, G0 and G4 families. It is an `IRandomAccessMemory`, so `Record<T>`, `BumpAllocator` and every other user of the contract work on it unchanged.

Header:

- `#include <Drivers/Memory/EEPROM/FlashEeprom.h>`

```cpp
#include <Drivers/Memory/EEPROM/FlashEeprom.h>
#include <Drivers/Memory/RandomAccess/BumpAllocator.h>
#include <Drivers/Memory/RandomAccess/Record.h>
#include <Drivers/Memory/RawFlash/IRawFlash.h>

ResultStatus UseEeprom(IRawFlash &part) {
    EEPROM::FlashEeprom<256, 8> eeprom;
    ResultStatus status = eeprom.Init(part);
    if (status != ResultStatus::ok) {
        return status;
    }

    RandomAccess::BumpAllocator allocator(eeprom, MemoryRange{0, 256});
    RandomAccess::Record<uint32> counter(allocator);
    return counter.Set(42);
}
```

## Template parameters

`EEPROM::FlashEeprom<Capacity, ChunkSize = 8, Lookup lookup = Lookup::scan>`:

- `Capacity`: the bytes of the emulated device. It is a multiple of `ChunkSize`.
- `ChunkSize`: 4 to 64 bytes. The chunk is the unit of a write: a write that covers part of a chunk reads the chunk, merges the new bytes, and writes the whole chunk as one log record.
- `lookup`: `Lookup::scan` keeps no RAM, and a read scans the active unit of the log. `Lookup::mirror` keeps `Capacity` bytes of RAM, filled at `Init`, so a read is a copy.

The compile-time checks refuse a `ChunkSize` outside 4 to 64, a `Capacity` that is not a whole number of chunks, and a chunk count above the 65520 keys the log takes below its reserved range. Each refusal is a `static_assert` with a message that starts with `FlashEeprom:`.

## Operations

| Method | Does | Results |
|--------|------|---------|
| `Init(part)` | Checks that the live chunks fit one unit, then recovers the log, and fills the mirror with `lookup::mirror` | `outOfMemory` when the live chunks, the copy-complete record and one more chunk record do not fit one erase unit, before the part is written; `noInit` for a part of capacity 0; the log's `invalidParameter` for a geometry it refuses |
| `Read(address, data)` | Reads the chunks the range covers. A chunk that was never written reads as 0xFF | `noInit` before `Init`; `outOfRange` past the capacity |
| `Write(address, data)` | Writes each chunk the range covers as one log record | `noInit` before `Init`; `outOfRange` past the capacity; the log's `filled`, `writeError` or `powerFailure` otherwise |
| `GetCapacity()` | The capacity, or 0 before a successful `Init` | |

The bound of `Init` is 8 bytes of unit header (or the write unit, when it is larger), plus `Capacity / ChunkSize` records of `8 + ChunkSize` bytes padded to the write unit, plus the copy-complete record, plus one more record, all in one erase unit. For a 512-byte unit with write unit 1 and `ChunkSize` 8, that is 30 chunks at most.

## Power cuts

A chunk is one log record, so each chunk after a power cut reads its old bytes or its new ones. A `Record<T>` whose bytes lie inside one chunk is therefore atomic: after a cut and a reboot that runs `Init`, it reads the old value or the new one, never a mix. A `Record<T>` placed across a chunk edge is not: a write that crosses a chunk edge writes one record per chunk, so a cut between them leaves the chunks before it new. Place records so that they do not cross a chunk edge, for example with `ChunkSize` 8 and `uint32` records at addresses that are multiples of 4.

The log is power-safe on its own, so a cut never loses a chunk that was written before the write that was cut.

## Costs

The costs are for a device of `Capacity` bytes with every chunk written, on a unit of `U` bytes, a header `H` of 8 bytes (or the write unit when it is larger), a copy-complete record `C` of 8 bytes padded to the write unit, and a chunk record `r = (8 + ChunkSize)` padded to the write unit. `L = Capacity / ChunkSize` is the live record count.

- **Flash bytes per chunk write:** `r`, plus the copy of a compaction spread over the writes between two compactions: `(H + L * r + C) / k`, where `k = (U - H - C - L * r) / r`, rounded down, is the number of writes between two compactions.
- **Erases per KB written:** `(1024 / ChunkSize) / k`.

For the F411 sector of 16 KB as `U`, write unit 1, and a 1 KB device:

| `ChunkSize` | Record `r` | Live `L` | Writes between compactions `k` | Flash bytes per write | Erases per KB written |
|---:|---:|---:|---:|---:|---:|
| 4 | 12 | 256 | 1108 | 14.8 for a 4-byte write | 0.231 |
| 8 | 16 | 128 | 895 | 18.3 for an 8-byte write | 0.143 |
| 64 | 72 | 16 | 211 | 77.5 for a 64-byte write | 0.076 |

On a G0 or G4 with write unit 8, a 4-byte chunk is padded to a 16-byte record, so the same 1 KB device costs 21.4 flash bytes per 4-byte write and 0.334 erases per KB written. The other two rows do not change, since their records are already a multiple of 8.

A write that compacts blocks for one erase of the unit, then for one program and one read-back for each live record, and the copy-complete record. The reads of the copy grow with the square of the record count of the unit, as the [flash log](../FlashLog/README.md#costs) page explains. On a single-bank part the erase stalls every fetch from flash, so keep writes out of interrupt context.

The code size, measured at -Os on top of the flash log over the internal flash with the stub adapter of the size probe, is 460 bytes of text on a Cortex-M4 and 464 on a Cortex-M0+ for `scan`, and 592 and 560 for `mirror`. `scan` keeps no RAM. `mirror` keeps `Capacity` bytes of RAM, in the object.

## Layers

`FlashEeprom` is a `FlashLog<ChunkSize>` on an `IRawFlash`. The log is the one of the [flash log](../FlashLog/README.md) page, so the rules for the write unit, the rewrite rule and the erase unit are the log's.
