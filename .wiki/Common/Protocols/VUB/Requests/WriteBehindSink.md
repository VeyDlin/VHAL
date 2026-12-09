# VUB::WriteBehindSink

`WriteBehindSink(ISink& inner, std::span<uint8> stage)` is an `ISink` that writes behind `inner`. The parts of an upload arrive 2 KB at a
time, and a device's storage pays a command for each write. The decorator copies the parts into the stage, one contiguous run at a time, and
gives `inner` the run in one write when it is full, when the next part does not continue it, or when the transfer commits.

The stage belongs to the caller, as in [ReadAheadSource](ReadAheadSource). The run is one start offset and a count of bytes in the stage.

## Writes

- **Empty stage.** The run starts at the write's offset.
- **Continuation.** A write at the run's end that fits is appended.
- **Otherwise.** The run is flushed, and a new run starts at the write's offset.
- **Full.** When the run fills the stage, it is flushed.
- **Longer than the stage.** The run is flushed, and the write goes straight to `inner`.

Bounds are checked by `inner`. The decorator does not know the capacity of `inner`, so a part past it is refused when the run that holds it
is flushed, and the transfer ends then with that error.

## Flush

A flush writes the run with one `inner.Write`.

- A `busy` from `inner` keeps the run, and the flush's caller gets `busy`. For a full run, the part that filled it is kept in the run and
  `busy` is returned, so the receiver asks for it again; the second write of the part goes into the run again or, once the run is written,
  into a new one. The data is the same bytes at the same offset either way.
- Any other error empties the run, and the caller gets the error. The transfer ends with it.

## ReadBack and Commit

- `ReadBack(offset, bytes)`: when the range shares a byte with the run, the run is flushed first, so `inner` holds the bytes that are read.
  A probe of an empty range goes to `inner` as it is, so the answer `notSupported` of a sink without read-back still reaches the receiver.
- `Commit()`: flushes the run, then calls `inner.Commit()`. A `busy` flush is returned as `busy`, so the commit is asked again.

## Finish

`Finish(result, size, crc)` flushes the run on a best-effort basis, and ignores the flush's answer, since the transfer's result is the
result given. Then it calls `inner.Finish` with that result.

## Cost

- One virtual call and one copy per part.
- One `inner.Write` per stage, and the tail at `Commit`.
- The stage is the buffer's size of memory, which the caller owns and sizes.

## Where it is used

- The demo's upload on the ESP32-P4 writes the card through a 64 KB stage (`.demo/ESP32P4/README.md`).
- The receiver's CRC read-back (`ReadBack`) of an upload runs over the run, so the run is flushed before the read-back.

See also [Transfers](Transfers) for `ISink` and the `Commit` contract, and [ReadAheadSource](ReadAheadSource) for the download side.
