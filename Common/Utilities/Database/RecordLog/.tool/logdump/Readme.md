# logdump

PC tool for the record log of the nRF52840 demo (`.demo/NRF52840/Application/DemoLogDownload`). It fills the log on the device, reads the log region back over USB, and decodes the records. It can write them to CSV.

The tool runs on libusb (Windows, Linux and macOS). On Windows the device has a WinUSB interface, so the libusb backend opens it with the WinUSB driver.

## Build

Windows, with MinGW-w64 g++, CMake and Ninja:

```
cmake -S Common/Utilities/Database/RecordLog/.tool/logdump -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=g++
cmake --build build
```

The configure step downloads libusb 1.0.30 into usbbench's `third_party/` folder, once, and checks its SHA-256. It needs 7-Zip on the path. Linux and macOS use the system libusb-1.0.

The sources of the USB backends and the device selection are usbbench's. logdump builds them from there, so there is one copy.

## Commands

```
logdump info
logdump fill
logdump fill --records 1000
logdump download --out log.bin
logdump download --out log.bin --csv log.csv
logdump download --out first-4mb.bin --mb 4
logdump abort
```

- `info`: the version, the region, the erase unit, the record and slot sizes, the state, the record counts, the error status, the stream counter, and the capacity in records.
- `fill`: appends records until the log is at its usable capacity. The count is the one `info` shows, so the ring does not wrap.
- `fill --records N`: appends N records. N above the capacity is allowed, and the ring wraps. N is at least 1.
- `download --out PATH`: reads the whole region (15 MB by default) to PATH, then decodes it and prints the totals.
- `download --mb N`: reads the first N MB of the region. N is at least 1, and the read must not pass the region.
- `download --csv PATH`: also writes one row per good record, in decode order.
- `abort`: stops a fill or a stream and returns the device to idle. It prints the state after that.

The device must be idle to start a fill or a download. If it is not, the tool prints the state. Run `logdump abort` first. The tool never sends an abort on its own.

Options:

| Option | Used by | Meaning |
|---|---|---|
| `--serial TEXT` | all | The device with this serial number. Needed when more than one board is attached. |
| `--out PATH` | download | The raw region bytes. Required. |
| `--csv PATH` | download | One CSV row per good record. |
| `--mb N` | download | The first N MB of the region. 1 MB is 1,048,576 bytes. |
| `--records N` | fill | The number of records to append. |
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
- the first and last record, as Unix milliseconds and as UTC text
- the first and last sequence number

A CRC failure is a slot that was programmed and does not match its checksum. A damaged sector has a header that does not check out. Both are normal after a power cut, so they do not change the exit code.

## Progress lines

The download line is redrawn about every 250 ms:

```
[##########----------] 7.4 / 15.0 MB  49%  4.5 Mbit/s  ETA 14 s
```

- The bar is 20 characters. `#` is done, `-` is left.
- The sizes are MB (1,048,576 bytes).
- The rate is Mbit/s (10^6 bits per second), the way internet speeds are counted.
- The ETA uses the average rate so far.

The fill line counts records:

```
[##########----------] 217370 / 434741 records  49%  ETA 10 s
```

The ETA is `--` until the first record is written. Before that the device erases the region.

At the end, each command prints the elapsed time. Download also prints the average Mbit/s. Fill prints the records per second while writing.

## Protocol

The requests are vendor requests to interface 0 (bmRequestType 0xC1 for GetInfo, 0x41 for the others). The bulk IN endpoint is 0x81. The bulk OUT endpoint is 0x02. Every multi-byte value is little-endian. The definitions are in `Common/Utilities/Database/RecordLog/.tool/common/LogDownloadProtocol.h`.

| Request | Code | Direction | wValue | Data stage | Meaning |
|---|---|---|---|---|---|
| GetInfo | 0x01 | IN | 0 | 48 bytes | The device state and the log layout. |
| StartFill | 0x02 | OUT | 0 | 4 bytes: record count (u32) | Appends that many records. Refused unless idle. |
| StartRead | 0x03 | OUT | 0 | 8 bytes: offset (u32), length (u32) | Streams the raw region bytes on bulk IN, then returns to idle. Refused unless idle, or when the range leaves the region. |
| Abort | 0x04 | OUT | 0 | none | Stops a fill or a stream and returns to idle. Always accepted. |

The GetInfo answer has these fields, in order: version (u32), region start (u32), region bytes (u32), erase unit bytes (u32), record bytes (u32), slot bytes (u32), state (u32), records written (u32), records requested (u32), error status (u32), stream bytes sent (u64).

The states are 0 Idle, 1 Filling, 2 Streaming and 3 Error. An Error holds until `logdump abort`.

## Exit codes

| Code | Meaning |
|---|---|
| 0 | Success. |
| 1 | Device or USB failure, or a device that is not idle. |
| 2 | Usage error: a bad command or option. |
| 3 | Data or file error: a layout the decoder cannot read, or a file that cannot be written. |
