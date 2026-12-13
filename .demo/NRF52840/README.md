# NRF52840 demo: SPI NOR over SPIM3

A bring-up demo for the nRF52840 (1 MB flash, 256 KB RAM). It prints over an RTT channel and runs VHAL's SPI NOR driver on an external W25Q128JV flash, on SPIM3. The test runs once at start, and the board then idles, so the RTT channel keeps its text for the host to read.

## Image placement

The image is linked for the application region only:

| Region | Range | Use |
|--------|-------|-----|
| Flash | `0x26000` to `0xED000` | The image: vector table first at `0x26000` |
| RAM | `0x20000008` to `0x20040000` | The image's data, bss, stack (8 KB) |

The chip below `0x26000` (the MBR, and the bootloader or SoftDevice) and the range from `0xED000` to `0x100000` are not touched. The linker script is `NRF52840_APP.ld`. `VTOR` is moved to the image's vector table at start.

## Wiring

| Signal | Pin (port * 32 + pin) | Notes |
|--------|-----------------------|-------|
| Flash chip select (CSN) | 2 (P0.02) | GPIO, driven in software by the SPI adapter (not the hardware CSN pin) |
| SCK | 47 (P1.15) | SPIM3 |
| MOSI | 43 (P1.11) | SPIM3 |
| MISO | 45 (P1.13) | SPIM3 |
| Flash rail enable | 13 (P0.13) | Output, set high before the flash is used; 10 ms settle |

The SPI clock is 8 MHz. The NOR test reads the flash over this clock.

## The console

The console is RTT channel 0 (`Common/Protocols/Rtt`, up buffer 1024 bytes, down buffer 64 bytes). The control block is in the image's RAM and is found by its id text `SEGGER RTT`. The host reads it with a SEGGER-compatible RTT client. A full up buffer trims a write: the text that does not fit is dropped, and the rest of the test keeps running.

The printed lines:

| Line | Meaning |
|------|---------|
| `nRF52840 NOR test` | Banner |
| `FICR part ... variant ... device id ...` | The chip's FICR identity |
| `spi clock ... Hz` | The clock the SPI adapter installed |
| `1 JEDEC ID` | The result of 9Fh; `EF 40 18` is the W25Q128JV |
| `2 SFDP` | The parsed geometry and the part's maxima |
| `3 unique ID`, `3 status 1`, `3 status 2` | 4Bh and the status registers 05h and 35h |
| `4 erase 4 KB` | The sector erase at `0xFFF000`, with its time |
| `5 blank read back` | The count of bytes not `0xFF` after the erase (expected 0) |
| `6 program ...`, `6 read back and compare` | The counter pattern, page by page, and the compare |
| `7 erase 64 KB`, `7 blank check` | The block erase at `0xFF0000` and the blank check |
| `8 read 1 MB` | A 1 MB read from `0x0`, with the time and the rate in Mbit/s |
| `done` | The end of the test |

A failed step prints its status and the test stops with `sector test failed` or `block test failed`.

## Erase and program limits

The test erases and programs only the top 64 KB of the flash (`0xFF0000` to `0xFFFFFF`). Any erase or program outside that range is refused by the test. This is the one area the demo may change.

## Not verified

- The 4Bh (unique ID) command is not in the repository's flash documentation. Its answer is printed as read, and it must be checked against the part's datasheet.
- SR3 (15h) is not read: the repository does not list it.
- The SPIM3 errata are not handled (see the SPI adapter page).
