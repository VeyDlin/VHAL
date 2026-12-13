# Log Download

The nRF52840 log download demo (`NRF52840LogDownload`) fills a record log of `SensorRecord` on the module's W25Q128JV, and streams the raw region to a PC over USB bulk. The PC tool `logdump` fills the log, downloads it and decodes it. The tool's build and commands are in `Common/Utilities/Database/RecordLog/.tool/logdump/Readme.md`.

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

## Requests

All requests go to interface 0. Multi-byte values are little-endian. The codes and offsets are in `LogDownloadProtocol.h`.

| Request | Direction | Code | Data stage | Refused when |
|---|---|---|---|---|
| `GetInfo` | IN | 0x01 | 48 bytes: version, region start and size, erase unit, record and slot bytes, state, records written and requested, error status, stream bytes sent | never |
| `StartFill` | OUT | 0x02 | 4 bytes: record count | not idle, or count 0 |
| `StartRead` | OUT | 0x03 | 8 bytes: offset, length | not idle, or range outside the region |
| `Abort` | OUT | 0x04 | none | never |

The state is idle, filling, streaming or error. An error holds until `Abort`.

## Region and Capacity

- A slot is the 32-byte record and its CRC-32: 36 bytes. A sector holds 1819 slots after its 32-byte header.
- With erase-ahead on, the sector after the head stays erased, so 239 of the 240 sectors hold records: 434741 records in total.
- A fill of that count fills the region without a wrap.
- A larger fill wraps the ring and drops the oldest records.

## Download

- A stream sends the raw region bytes. The device sends exactly the requested length, then returns to idle.
- The PC decodes the image with the on-flash format in `Format.h`: sectors in sequence order, the slots of each sector until the first erased slot, and the CRC of each slot.

## Tests

- The decoder is tested on a host, against a real `RecordLog::Log` over the W25Q16JV model: a non-wrapped image, a broken CRC, and a wrapped ring.
- The capacity count and the progress line are tested on a host.
- The nRF52840 demo is not tested on a host. It is built for the four nRF targets, and it is run on the board.
