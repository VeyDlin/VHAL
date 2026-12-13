# Ring Store Download

The nRF52840 ring store download demo (`NRF52840RingStoreDownload`) fills a ring store of `SensorRecord` on the module's W25Q128JV, and streams it to a PC over USB bulk. The PC tool `ringstore` fills the store, downloads it and decodes it. The tool's build and commands are in `Common/Utilities/Database/RingStore/.tool/ringstore/Readme.md`.

## Table of Contents

- [Device](#device)
- [Requests](#requests)
- [Region and Capacity](#region-and-capacity)
- [Download](#download)
- [Resume](#resume)
- [Tests](#tests)

## Device

- A 15 MB region at address 0 of the flash, in 240 erase units of 64 KB, through `SpiNorBlockView`.
- SPI at 32 MHz.
- A vendor bulk device with WinUSB: product ID `0x000B`, interface GUID in `DemoProducts.h`, bulk IN `0x81`, bulk OUT `0x02`.
- The records are `MakeRecord(0..count-1)`, appended from the main loop. The USB interrupt never appends.
- The store is mounted at start, so `GetInfo` reports its positions as soon as the device runs.
- The protocol version is 3. The PC refuses a device that answers another version.

## Requests

All requests go to interface 0. Multi-byte values are little-endian. The codes and offsets are in `DownloadProtocol.h`.

| Request | Direction | Code | Data stage | Refused when |
|---|---|---|---|---|
| `GetInfo` | IN | 0x01 | 84 bytes, see below | never |
| `StartFill` | OUT | 0x02 | 4 bytes: record count | not idle, or count 0 |
| `StartRead` | OUT | 0x03 | 12 bytes: offset, length, stream id | not idle, or range outside the region |
| `Abort` | OUT | 0x04 | none | never |
| `StartSectors` | OUT | 0x05 | 12 bytes: from position, stream id | not idle |

`StartRead` streams raw region bytes. `StartSectors` streams whole sectors from the one that holds a position, so the PC gets records and not raw bytes. Both take a stream id, a 32-bit value chosen by the PC for each run. The device writes it into the stream header, so the PC can tell its stream from the bytes of an earlier one.

The state is idle (0), filling (1), streaming (2), error (3), formatting (4) or preparing (5). Filling is a fill that is accepted and not yet formatted. Formatting is the erase of the region at the start of a fill; `GetInfo` reports the erase units done and the total during it. Preparing is a `StartSectors` that the device is still resolving: no byte goes out on bulk IN, and the stream starts when the state turns to streaming. An error holds until `Abort`.

### GetInfo (84 bytes)

| Offset | Size | Field |
|---|---|---|
| 0 | u32 | protocol version (3) |
| 4 | u32 | region start, as a flash address |
| 8 | u32 | region size in bytes |
| 12 | u32 | erase unit in bytes |
| 16 | u32 | record size in bytes |
| 20 | u32 | slot size in bytes (record and CRC-32) |
| 24 | u32 | state |
| 28 | u32 | records written by the current or the last fill |
| 32 | u32 | records requested by the current or the last fill |
| 36 | u32 | error status (`ResultStatus`), 0 when none |
| 40 | u64 | stream bytes sent (region bytes, without the header) |
| 48 | u32 | erase units erased by the current format |
| 52 | u32 | erase units of the region |
| 56 | u64 | oldest position the store holds; an empty store gives the end position |
| 64 | u64 | end position: the position the next record gets |
| 72 | u32 | slots per sector; zero before the store is mounted |
| 76 | u32 | sectors of the store, oldest to newest; zero before the store is mounted |
| 80 | u32 | sectors of the current or the last `StartSectors` stream; zero while preparing |

The fields at 0 to 52 are the same as in version 2; the fields from 56 on are new. The PC reads `streamSectorCount` once the state is streaming, and it sizes the bulk transfer from it.

### StartRead (12 bytes)

The data stage is the region offset (u32), the length (u32) and the stream id (u32). The device answers with a stream header (below), then the region bytes `[offset, offset + length)`.

### StartSectors (12 bytes)

The data stage is the position the stream starts from (u64), then the stream id (u32). The device finds the sectors that hold the positions from that one on, and streams them whole, in ring order from the oldest of them to the newest:

- A position in a sector starts the stream at that sector. The records of the sector below the position are sent too, and the PC drops them.
- A position below the oldest one starts the stream at the oldest sector, and sets the start-clamped flag. The positions from the requested one up to the oldest are gone from the store.
- A position at or past the end gives a stream of no sectors: the header alone.
- A position in a run of skipped sequences starts at the next sector that the store holds.

The sectors are the store's whole erase units, including the blank tail of the newest one. Each erase unit is one sector.

## Region and Capacity

- A slot is the 32-byte record and its CRC-32: 36 bytes. A sector holds 1819 slots after its 32-byte header.
- With erase-ahead on, the sector after the head stays erased, so 239 of the 240 sectors hold records: 434741 records in total.
- A fill of that count fills the region without a wrap.
- A larger fill wraps the ring and drops the oldest records.

## Download

Every stream starts with a 16-byte header, little-endian, no padding. Then the stream's bytes follow, packed with no gap. Every packet is full (64 bytes) except the last packet of the stream, so no short packet ends the host's read in the middle. The device then returns to idle.

A `StartRead` stream header (`StreamHeaderLayout`):

| Offset | Size | Field |
|---|---|---|
| 0 | u16 | magic `0x4C53` |
| 2 | u16 | protocol version (3) |
| 4 | u32 | stream id of the request |
| 8 | u32 | region offset of the first byte after the header |
| 12 | u32 | number of region bytes after the header |

A `StartSectors` stream header (`SectorStreamHeaderLayout`):

| Offset | Size | Field |
|---|---|---|
| 0 | u16 | magic `0x4C53` |
| 2 | u16 | protocol version (3) |
| 4 | u32 | stream id of the request |
| 8 | u32 | sequence of the first sector; the later sectors carry their own in their sector headers |
| 12 | u16 | number of sectors after the header |
| 14 | u16 | flags: bit 0 is start-clamped (`0x0001`) |

The bytes after a `StartSectors` header are `sectorCount` whole erase units in ring order. A stream wraps the region's end at most once, so the device sends it from one or two runs of the region.

- The PC skips every byte before its own header, so the stale data of an earlier stream in the pipe is discarded. The header may start at any byte, and may be split between two USB transfers. If more than 65536 bytes come before the header, the PC gives up and sends Abort.
- Before a download the PC reads the state. A stream or an error of an earlier run is stopped or cleared with Abort and a drain of the pipe. A fill that is still running is not aborted: the PC reports it and stops. A state of preparing is waited for, up to 10 seconds, and then aborted.
- The PC decodes the sectors with the on-flash format in `Format.h`: the slots of each sector until the first erased slot, and the CRC of each slot. It reads format version 1 and version 2 sector headers. The records of each sector are checked, and each record's position is the sector's first position plus its slot. A sector stream is decoded one sector at a time as it arrives; its summary is counted incrementally.
- A `StartRead` download prints the first and last position of the good records, their first and last time from the record's own time field, and one line per backward step of that time, with the position where it happens.

## Resume

`ringstore download --from N --csv out.csv` streams from position N. `ringstore download --resume --csv out.csv` continues an earlier CSV after its last complete line.

- The CSV's first column is `position`, in every CSV download. Its header is `position,unixMs,latitude,longitude,gyro_x,gyro_y,gyro_z,accel_x,accel_y,accel_z,heartRate,altitude`.
- The rows of a sector are written, and the file flushed, as soon as the sector is whole in the stream. A download that stops part way keeps every whole sector it received. A crash loses at most the sector in flight, and the stream is not held whole in memory.
- A line is complete when it ends in a newline. The resume starts after the position of the last complete line. A torn last line, one with no newline, is cut from the file and downloaded again.
- A missing, empty, or header-only file starts at the oldest position. A file that holds a torn header is rewritten with the header.
- A last complete line that is neither the header nor a record line is refused, and the file is not changed.
- If the start is below the oldest position, the download starts at the oldest and says so: `positions A to B were overwritten before this download`, where A is the requested start and B is the oldest position minus one.
- If the store has no record from the start on, the download writes nothing new and says `nothing new: the store's next position is E`, where E is the end position.
- `ringstore info` prints the oldest and the end position.

## Tests

- The decoder is tested on a host, against a real `RingStore::Store` over the W25Q16JV model: a non-wrapped image, a broken CRC, and a wrapped ring.
- The stream synchronizer is tested on a host: stale bytes before the header, a header of another stream, the 64 KB limit, a header split across two transfers, and the sector stream header with its flags.
- The protocol is tested on a host: the GetInfo offsets and decoding, the refusal of another version, the split of a sector stream into runs (none, one, or two, with the region start), and the stage pieces of a stream that crosses the region's end.
- The resume is tested on a host: an empty, header-only, complete, torn-row, torn-header, and foreign-line CSV, and the message texts.
- The sector download is tested on a host end to end: every start position of a store on the W25Q16JV model, the sector starts, the end, a start past the end, and a start below the oldest position.
- A sector stream cut after two and a half sectors leaves the rows of the two whole sectors in the CSV, and a resume from that file (with a torn row after it, once from the end and once from inside a sector) gives the CSV of an uncut run, byte for byte.
- The nRF52840 demo is not tested on a host. It is built for the four nRF targets, and it is run on the board.
