# VUB::PC files: FileSource and FileSink

A file as the data of a transfer, and a file as its place. They are the PC's end of a transfer: a download writes into a `FileSink`, and an
upload reads from a `FileSource`. Headers: `Common/Protocols/VUB/PC/FileSource.h` and `Common/Protocols/VUB/PC/FileSink.h`. Namespace
`VUB::PC`. They use the C++ standard library (`<fstream>`, `<filesystem>`), so they are for the PC only: a microcontroller uses
`MemorySource` and `MemorySink` over its memory (`Requests/Transfer.h`). See the [PC page](README) for the links.

## FileSource

`FileSource` is an `ISource` (see the transfer contracts in `Requests/Transfer.h`).

```cpp
VUB::PC::FileSource source("image.bin");
if (source.Open() != ResultStatus::ok) {
	// the file is missing, cannot be opened, or is over 4 GiB; source.Status() gives the same result
}

link.Send<BootCommand::write>(ImageInfo{...}, source);         // an upload
```

- `Open()` opens the file and reads its size. The size of a file over 4 GiB (the largest size an offset holds) is `outOfRange`, a missing
  file is `notFound`, and any other file that cannot be opened is `ioError`. The source reads nothing after an error, and `Read` returns
  `notAvailable`.
- `Size()` is the size the file had at `Open`.
- `Read(offset, bytes)` seeks and reads. A read past the end is `outOfRange`. A read that comes up short, because the file shrank after
  `Open`, is `ioError`.
- `Tag()` changes when the file changes. It is the file's current size, XOR the low 32 bits of its last-write time, XOR the high 32 bits of
  that time. A rewritten file gets a new time, so a resumed download sees a different tag and starts again. A file that cannot be read
  has the tag 0.
- `Crc32()` is the CRC-32 of the whole file, `Checksum::Crc32IsoHdlc` (CRC-32/ISO-HDLC, the check value of `123456789` is `0xCBF43926`).
  It is computed from the file the first time it is asked, read in chunks, and kept. A later change to the file is not seen by the same
  source.

## FileSink

`FileSink` is an `ISink`.

```cpp
VUB::PC::FileSink sink("log0.bin");
if (sink.Open() != ResultStatus::ok) {
	// the directory does not exist (notFound), or the file cannot be opened (ioError)
}

link.Send<LogCommand::read>(LogRead{0}, sink);                  // a download
// later, when the transfer has ended:
if (sink.FinalResult() == ResultStatus::ok) {
	uint32 size = sink.FinalSize();
	Result<uint32> crc = sink.FinalCrc();                    // notSupported when the transfer had no CRC
}
```

- `Open()` creates the file when it is missing, and otherwise opens it without truncating it. A resumed transfer keeps the bytes that are
  already in the file. A path whose directory does not exist is `notFound`, and any other failure to open is `ioError`.
- `Write(offset, bytes)` seeks and writes. The file grows when the bytes go past its end. After an error, `Write` and `ReadBack` return
  `notAvailable`.
- `ReadBack(offset, bytes)` seeks and reads the bytes that were written. The receiver uses it for the CRC check (`TransferCrc`). A short
  read is `ioError`.
- `Finish(result, size, crc)` is called once, when the transfer ends. It flushes and closes the file, and keeps what it was given:
  - with `ok`, the file is truncated to `size`, which removes any bytes past the end of the data (a resumed download can leave some);
  - with an error, the file is kept as it is, so the application can resume the transfer with a new `FileSink` on the same path.
- `Finished()`, `FinalResult()`, `FinalSize()` and `FinalCrc()` give the application what `Finish` got. `FinalResult` is `ioError` when
  the file could not be flushed or truncated, even though the transfer itself was `ok`.

## Errors

| Case | Result |
|---|---|
| `FileSource` over a missing file | `Open` is `notFound`; `Read` and `Crc32` report `notAvailable` |
| `FileSource` over 4 GiB | `Open` is `outOfRange` |
| `FileSource` read past the end | `outOfRange` |
| `FileSource` file shrank after `Open` | a short read: `ioError` |
| `FileSink` path in a missing directory | `Open` is `notFound`; `Write` reports `notAvailable` |
| `FileSink` write that fails | `ioError` from `Write`; the transfer ends with that error |

## Tests

`.test/TestVubFileTransfer.cpp` runs a download of 5000 bytes from a file into a file, and an upload the other way, through the requests
models of the host tests, with the bytes compared. Both run with and without `TransferCrc()`. The same test checks the tag after a
rewrite, the CRC against `Crc32IsoHdlc`, the resume and truncate rules of `FileSink`, and the error paths above. Its files are made under
the temporary directory and removed.
