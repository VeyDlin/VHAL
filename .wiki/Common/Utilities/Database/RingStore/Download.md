# Ring Store Download

The nRF52840 ring store download demo (`NRF52840RingStoreDownload`) fills a ring store of `SensorRecord` on the module's W25Q128JV, and streams the raw region to a PC over USB bulk. The PC tool `ringstore` fills the store, downloads it and decodes it. The tool's build and commands are in `Common/Utilities/Database/RingStore/.tool/ringstore/Readme.md`.

## Table of Contents

- [Device](#device)
- [Requests](#requests)
- [Region and Capacity](#region-and-capacity)
- [Download](#download)
- [Tests](#tests)

## Device

- A 15 MB region at address 0 of the flash, in 240 erase units of 64 KB, through `SpiNorBlockView`.
- SPI at 32 MHz.
- A vendor bulk device with WinUSB: product ID `0x000B`, interface GUID in `DemoProducts.h`, bulk IN `0x81`, bulk OUT `0x02`.
- The records are `MakeRecord(0..count-1)`, appended from the main loop. The USB interrupt never appends.
- The protocol version is 2. The PC refuses a device that answers another version.

## Requests

All requests go to interface 0. Multi-byte values are little-endian. The codes and offsets are in `DownloadProtocol.h`.

| Request | Direction | Code | Data stage | Refused when |
|---|---|---|---|---|
| `GetInfo` | IN | 0x01 | 56 bytes: version, region start and size, erase unit, record and slot bytes, state, records written and requested, error status, stream bytes sent, erase units done and total | never |
| `StartFill` | OUT | 0x02 | 4 bytes: record count | not idle, or count 0 |
| `StartRead` | OUT | 0x03 | 12 bytes: offset, length, stream id | not idle, or range outside the region |
| `Abort` | OUT | 0x04 | none | never |

`StartRead` takes a stream id, a 32-bit value chosen by the PC for each run. The device writes it into the stream header, so the PC can tell its stream from the bytes of an earlier one.

The state is idle, filling, streaming, error or formatting. Filling is a fill that is accepted and not yet formatted. Formatting is the erase of the region at the start of a fill; `GetInfo` reports the erase units done and the total during it. An error holds until `Abort`.

## Region and Capacity

- A slot is the 32-byte record and its CRC-32: 36 bytes. A sector holds 1819 slots after its 32-byte header.
- With erase-ahead on, the sector after the head stays erased, so 239 of the 240 sectors hold records: 434741 records in total.
- A fill of that count fills the region without a wrap.
- A larger fill wraps the ring and drops the oldest records.

## Download

- A stream starts with a 16-byte header, then the region bytes. The header holds the magic `0x4C53`, the protocol version 2, the stream id of the request, the region offset of the first byte, and the number of region bytes after the header. All fields are little-endian.
- The bulk IN transfer of a stream carries 16 plus the requested length bytes, packed with no gap. Every packet is full (64 bytes) except the last packet of the stream, so no short packet ends the host's read in the middle. The device then returns to idle.
- The PC skips every byte before its own header, so the stale data of an earlier stream in the pipe is discarded. The header may start at any byte, and may be split between two USB transfers. If more than 65536 bytes come before the header, the PC gives up and sends Abort.
- Before a download the PC reads the state. A stream or an error of an earlier run is stopped or cleared with Abort and a drain of the pipe. A fill that is still running is not aborted: the PC reports it and stops.
- The PC decodes the image with the on-flash format in `Format.h`: sectors in sequence order, the slots of each sector until the first erased slot, and the CRC of each slot. It reads format version 1 and version 2 sector headers, and it prints the first and last position of the good records, their first and last time from the record's own time field, and one line per backward step of that time, with the position where it happens.

## Tests

- The decoder is tested on a host, against a real `RingStore::Store` over the W25Q16JV model: a non-wrapped image, a broken CRC, and a wrapped ring.
- The stream synchronizer is tested on a host: stale bytes before the header, a header of another stream, the 64 KB limit, and a header split across two transfers.
- The capacity count and the progress lines, including the erase line, are tested on a host.
- The nRF52840 demo is not tested on a host. It is built for the four nRF targets, and it is run on the board.
