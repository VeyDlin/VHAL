# ringstore

PC tool for the ring store of the nRF52840 demo (`.demo/NRF52840/Application/DemoRingStoreDownload`). It fills the store on the device, reads the store region back over USB, and decodes the records. It can write them to CSV.

The tool runs on libusb (Windows, Linux and macOS). On Windows the device has a WinUSB interface, so the libusb backend opens it with the WinUSB driver.

## Build

Windows, with MinGW-w64 g++, CMake and Ninja:

```
cmake -S Common/Utilities/Database/RingStore/.tool/ringstore -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=g++
cmake --build build
```

The configure step downloads libusb 1.0.30 into usbbench's `third_party/` folder, once, and checks its SHA-256. It needs 7-Zip on the path. Linux and macOS use the system libusb-1.0.

The sources of the USB backends and the device selection are usbbench's. ringstore builds them from there, so there is one copy.

## Commands

```
ringstore info
ringstore fill
ringstore fill --records 1000
ringstore download --out store.bin
ringstore download --out store.bin --csv store.csv
ringstore download --out first-4mb.bin --mb 4
ringstore abort
```

- `info`: the protocol version, the region, the erase unit, the record and slot sizes, the state, the record counts, the error status, the stream bytes sent, and the capacity in records. During a format it also shows the erase units done of the total.
- `fill`: with no arguments, appends records until the store is at its usable capacity. The count is the one `info` shows, so the ring does not wrap. The first part of a fill erases the region; the progress line shows that as an erase bar.
- `fill --records N`: appends N records. N above the capacity is allowed, and the ring wraps. N is at least 1.
- `download --out PATH`: reads the whole region (15 MB by default) to PATH, then decodes it and prints the totals.
- `download --mb N`: reads the first N MB of the region instead of the whole region. N is at least 1, and the read must not pass the region.
- `download --csv PATH`: also writes one row per good record, in decode order.
- `abort`: stops a fill or a stream and returns the device to idle. It drains the data the stopped stream may still have in the USB pipe, then prints the state.

### Before a download

`download` brings the device to idle first. It reads the state with GetInfo, then:

- Streaming: a stream of an earlier run is still going. The tool prints `the device was still streaming for an earlier run; stopped it`, sends Abort and drains the pipe.
- Error: an earlier run left an error. The tool prints `the device was in an error state from an earlier run; cleared it`, sends Abort and drains the pipe.
- Filling or Formatting: a fill is running. The tool does not abort it. It prints the fill progress and `a fill is running: wait for it to finish, or run ringstore abort`, and exits with code 1.
- Idle: the tool drains the pipe, so stale data does not reach the download.

The download then starts a stream with a stream id it picks at random for this run. The bytes that arrive before the stream header belong to an earlier stream and are skipped. If more than 65536 such bytes arrive before the header, the tool prints `more than 65536 bytes of stale data before the stream header`, sends Abort and exits with code 1. A failed USB transfer also sends Abort.

`fill` does not stop anything on its own. It refuses to start unless the device is idle, and it prints the state if it is not. Run `ringstore abort` first.

Options:

| Option | Used by | Meaning |
|---|---|---|
| `--serial TEXT` | all | The device with this serial number. Needed when more than one board is attached. |
| `--out PATH` | download | The raw region bytes. Required. |
| `--csv PATH` | download | One CSV row per good record. |
| `--mb N` | download | The first N MB of the region. 1 MB is 1,048,576 bytes. Without it the whole region is read. |
| `--records N` | fill | The number of records to append. Without it the fill goes to the usable capacity. |
| `--help` | all | Print the usage. |

`fill` takes no `--mb`. Passing it is a usage error.

The CSV has this header and the record fields, unscaled:

```
unixMs,latitude,longitude,gyro_x,gyro_y,gyro_z,accel_x,accel_y,accel_z,heartRate,altitude
```

### Output of download

After the transfer, the tool prints:

- sectors valid, blank and damaged
- good records and CRC failures
- the first and last position: the store's number of each record, which only grows (`(sequence - 1)` times the slots of a sector, plus the slot)
- the first and last record, as Unix milliseconds and as UTC text, read from the record's own time field
- one line per backward step of the record time, for example `time moved back 900000 ms at position 103680`
- the first and last sequence number

A CRC failure is a slot that was programmed and does not match its checksum. A damaged sector has a header that does not check out. Both are normal after a power cut, so they do not change the exit code. The tool reads format version 1 and version 2 sector headers; the version 1 time in a header is not used.

## Progress lines

The download line is redrawn about every 250 ms:

```
[##########----------] 7.4 / 15.0 MB  49%  4.5 Mbit/s  ETA 14 s
```

- The bar is 20 characters. `#` is done, `-` is left.
- The sizes are MB (1,048,576 bytes).
- The rate is Mbit/s (10^6 bits per second), the way internet speeds are counted.
- The ETA uses the average rate so far.

The erase line shows the erase of a fill's format, in erase units (blocks):

```
erasing [##########----------] 120 / 240 blocks ETA 12 s
```

The ETA is `--` until the first unit is erased.

The fill line counts records once the erase is done:

```
[##########----------] 217370 / 434741 records  49%  ETA 10 s
```

The ETA is `--` until the first record is written.

At the end, each command prints the elapsed time. Download also prints the average Mbit/s. Fill prints the records per second while writing.

## Protocol

The requests are vendor requests to interface 0 (bmRequestType 0xC1 for GetInfo, 0x41 for the others). The bulk IN endpoint is 0x81. The bulk OUT endpoint is 0x02. Every multi-byte value is little-endian. The definitions are in `Common/Utilities/Database/RingStore/.tool/common/DownloadProtocol.h`. The protocol version is 2, and the tool refuses a device that answers another version.

| Request | Code | Direction | wValue | Data stage | Meaning |
|---|---|---|---|---|---|
| GetInfo | 0x01 | IN | 0 | 56 bytes | The device state and the store layout. |
| StartFill | 0x02 | OUT | 0 | 4 bytes: record count (u32) | Appends that many records. Refused unless idle. |
| StartRead | 0x03 | OUT | 0 | 12 bytes: offset (u32), length (u32), stream id (u32) | Starts a stream on bulk IN, then returns to idle. Refused unless idle, or when the range leaves the region. The stream id is picked by the tool; the stream header carries it back. |
| Abort | 0x04 | OUT | 0 | none | Stops a fill or a stream and returns to idle. Always accepted. |

The GetInfo answer has these fields, in order, at these byte offsets:

| Offset | Size | Field |
|---|---|---|
| 0 | u32 | version (must be 2) |
| 4 | u32 | region start |
| 8 | u32 | region bytes |
| 12 | u32 | erase unit bytes |
| 16 | u32 | record bytes |
| 20 | u32 | slot bytes |
| 24 | u32 | state |
| 28 | u32 | records written |
| 32 | u32 | records requested |
| 36 | u32 | error status |
| 40 | u64 | stream bytes sent (region bytes only, not the header) |
| 48 | u32 | erase units done (zero outside a format) |
| 52 | u32 | erase units total |

The states are 0 Idle, 1 Filling, 2 Streaming, 3 Error and 4 Formatting. Filling is a fill that is accepted and not yet formatted. Formatting is the erase of the region at the start of a fill. An Error holds until `ringstore abort`.

Each stream starts with a 16-byte header, then the region bytes. The bulk IN transfer carries 16 plus the length bytes in total.

| Offset | Size | Field |
|---|---|---|
| 0 | u16 | magic, 0x4C53 |
| 2 | u16 | version, 2 |
| 4 | u32 | stream id, the one of the StartRead request |
| 8 | u32 | region offset of the first region byte |
| 12 | u32 | number of region bytes after the header |

## Exit codes

| Code | Meaning |
|---|---|
| 0 | Success. |
| 1 | Device or USB failure, a fill that is still running during a download, or a stream the tool could not synchronise. |
| 2 | Usage error: a bad command or option. |
| 3 | Data or file error: a layout the decoder cannot read, or a file that cannot be written. |
