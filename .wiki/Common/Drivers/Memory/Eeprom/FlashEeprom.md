# Flash EEPROM

A byte-addressed EEPROM emulated over the [key-value store](../KeyValueStore/KeyValueStore.md) on an `IRawFlash`. It is for the parts with no EEPROM of their own, such as the internal flash of the F4, G0 and G4 families. It is an `IRandomAccessMemory`, so `Record<T>`, `BumpAllocator` and every other user of the contract work on it unchanged.

Header:

- `#include <Drivers/Memory/Eeprom/FlashEeprom.h>`

```cpp
#include <Drivers/Memory/Eeprom/FlashEeprom.h>
#include <Drivers/Memory/RandomAccess/BumpAllocator.h>
#include <Drivers/Memory/RandomAccess/Record.h>
#include <Drivers/Memory/RawFlash/IRawFlash.h>

ResultStatus UseEeprom(IRawFlash &part) {
    Eeprom::FlashEeprom<256, 8> eeprom;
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
- `ChunkSize`: 4 to 64 bytes. The chunk is the unit of a write: a write that covers part of a chunk reads the chunk, merges the new bytes, and writes the whole chunk as one record of a group.
- `lookup`: `Lookup::scan` keeps no RAM, and a read scans the active unit of the store. `Lookup::mirror` keeps `Capacity` bytes of RAM, filled at `Init`, so a read is a copy.

The compile-time checks refuse a `ChunkSize` outside 4 to 64, a `Capacity` that is not a whole number of chunks, and a chunk count above the 65520 keys the store takes below its reserved range. Each refusal is a `static_assert` with a message that starts with `FlashEeprom:`.

## Operations

| Method | Does | Results |
|--------|------|---------|
| `Init(part)` | Checks that the live chunks fit one unit, recovers the store, checks its layout, and fills the mirror with `lookup::mirror` | `outOfMemory` when the live chunks, the copy-complete record and one more chunk record do not fit one erase unit, before the part is written; `noInit` for a part of capacity 0; the store's `invalidParameter` for a geometry it refuses; `invalidData` for a store of another layout, which writes nothing |
| `Read(address, data)` | Reads the chunks the range covers. A chunk that was never written reads as 0xFF | `noInit` before `Init`; `outOfRange` past the capacity |
| `Write(address, data)` | Cuts the range into groups of whole chunks, at most `g` chunks each, and writes each group as one atomic store group | `noInit` before `Init`; `outOfRange` past the capacity; the store's `filled`, `writeError` or `powerFailure` otherwise. A failure stops the write, and the groups before it stay written |
| `GetAtomicBytes()` | The largest write that is atomic at any address, `(g - 1) * ChunkSize + 1` | 0 before a successful `Init` |
| `Format()` | Empties the store, so the device reads as erased. It also brings back a device that `Init` refused with `invalidData` | `noInit` when the device is too small for a store |
| `GetCapacity()` | The capacity, or 0 before a successful `Init` | |

The bound of `Init` is 8 bytes of unit header (or the write unit, when it is larger), plus `Capacity / ChunkSize` records of `8 + ChunkSize` bytes padded to the write unit, plus the copy-complete record, plus one more record, all in one erase unit. For a 512-byte unit with write unit 1 and `ChunkSize` 8, that is 30 chunks at most.

The group size `g` is the records one unit holds after the live set: `g = (unit room / record) - Capacity / ChunkSize`, where the unit room is the unit less its header and its copy-complete record. `Init` returns `outOfMemory` when `g` would be 0.

## Foreign layout

`Init` walks the live records of the store once. A record with a key past the chunk count, or with a length other than `ChunkSize`, is another layout: `Init` returns `invalidData` and writes nothing, and the device is not ready. `Format()` then empties the store, and the device works. A foreign record is never read as 0xFF silently.

## Power cuts

A write is cut into groups of whole chunks, and each group is one `KeyValueStore::WriteGroup`. After a power cut and a reboot that runs `Init`, the chunks of a group read all old or all new. A write of up to `GetAtomicBytes()` bytes is one group wherever it starts, so it is atomic: a `Record<T>` of that size reads the old value or the new one after a cut, never a mix, whatever its address.

A longer write is cut into groups of `g` chunks, and each group is atomic. A cut between two groups leaves the earlier groups new and the later ones old, so only the groups are atomic, not the whole write.

Worked sizes:

- A G0 with 2 KB pages (write unit 8) and a 512-byte device of 8-byte chunks: the record is 16 bytes, the room is `2048 - 8 - 8 = 2032`, so 127 records fit, and `g = 127 - 64 = 63`. `GetAtomicBytes()` is `62 * 8 + 1 = 497`.
- An F4 with a 16 KB sector (write unit 1) and a 1 KB device of 8-byte chunks: the room is `16384 - 8 - 8 = 16368`, so 1023 records fit, and `g = 1023 - 128 = 895`. `GetAtomicBytes()` is `894 * 8 + 1 = 7153`.

The store is power-safe on its own, so a cut never loses a chunk that was written before the write that was cut.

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

A write that compacts blocks for one erase of the unit, then for one program and one read-back for each live record, and the copy-complete record. The reads of the copy grow with the square of the record count of the unit, as the [key-value store](../KeyValueStore/KeyValueStore.md#costs) page explains. On a single-bank part the erase stalls every fetch from flash, so keep writes out of interrupt context.

The code size, measured at -Os on top of the key-value store over the internal flash with the stub adapter of the size probe, is 1312 bytes of text on a Cortex-M4 and 1336 on a Cortex-M0+ for `scan`, and 1256 and 1356 for `mirror`. `scan` keeps no RAM. `mirror` keeps `Capacity` bytes of RAM, in the object.

About 390 bytes of the `scan` text on a Cortex-M4 is the layout walk of `Init`, which refuses a foreign store. The walk is kept, because the refusal is part of `Init`. Merging the first and last chunk on every write would save about 100 bytes more, but it would make a full-chunk overwrite read the old chunk, so a damaged old record would fail a write that does not need it; that was rejected. The rows are differences of two probes that call different store operations, so they are approximate.

## Layers

`FlashEeprom` is a `KeyValueStore<ChunkSize>` on an `IRawFlash`. The store is the one of the [key-value store](../KeyValueStore/KeyValueStore.md) page, so the rules for the write unit, the rewrite rule and the erase unit are the store's.
