# VUB::ReadAheadSource

`ReadAheadSource(ISource& inner, std::span<uint8> stage)` is an `ISource` that reads ahead of `inner`. The transfer of a download reads its
source one part at a time, 2 KB at a time, and a device's storage pays a command for each read. The decorator reads the data in the stage's
size instead: a read that misses the stage refills it with one read of `inner`, of the stage's size or of the data that is left, whichever
is less. The parts that follow are then copied from the stage, so one inner read serves a stage's worth of parts.

The stage belongs to the caller. It is the caller's buffer, so the caller can place it where a DMA reads it with no bounce copy: on the
ESP32-P4 the SDMMC adapter moves a span straight only when its start and its length are multiples of the 64-byte cache line, and the
decorator's stage can be aligned to that (`Application/DemoVubSd/DemoVubSd.cpp`, `readStage`).

## Reads

- **Hit.** A read whose range lies inside the staged range is copied from the stage. Nothing reaches `inner`.
- **Miss.** Otherwise the stage is emptied, and `inner` is read into it: `min(stage.size(), Size() - at)` bytes at `at`. The read's bytes are then
  copied out of the stage.
- **Large read.** A read longer than the stage goes straight to `inner`, into the caller's span.
- **`busy`.** A `busy` of `inner` is returned as `busy`, and nothing is staged, so the next read asks `inner` again.
- **Other errors.** An error of `inner` is returned as it is, and nothing is staged.
- **Range.** A read that leaves the source is `outOfRange`, as `MemorySource` answers it, and `inner` is not read.

`Size()`, `Tag()` and `Crc32()` are `inner`'s.

## Invalidate

`Invalidate()` empties the stage. A caller whose inner data changed calls it, so that no read is served from the old data. The file service
does it when its volume changes (`Files/FileService.h`, `SetFileSystem`).

## Cost

- One virtual call per read, and the copy of the bytes.
- The stage is the buffer's size of memory, which the caller owns and sizes.
- A sequential read of parts costs one `inner` read per stage. A read that is not sequential refills the stage, so a random pattern costs
  one `inner` read per read, and a stage larger than the reads helps only when the reads are close together.

## Where it is used

- The demo's download and file `get` on the ESP32-P4 read the card through a 64 KB stage (`.demo/ESP32P4/README.md`).
- The CRC catch-up of a sender reads 32-byte chunks; they are served from one fill of the stage.

See also [WriteBehindSink](WriteBehindSink) for the upload side, and [Transfers](Transfers) for `ISource`.
