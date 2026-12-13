# RTT

A target-side channel of SEGGER-compatible Real-Time Transfer. The target writes text into an up buffer and reads bytes from a down buffer, and a host (a debugger, or OpenOCD with its RTT server) reads and writes the same memory. No UART or USB is used: the data moves through RAM, which the host reads while the target runs.

The layout is written from the public description of the control block, not from the SEGGER or OpenOCD sources. A host that knows that layout finds the block by its id.

| Item | Header | Page |
|---|---|---|
| Channel 0 (one up buffer, one down buffer) | `RttChannel.h` | this page |

```cpp
#include <Protocols/Rtt/RttChannel.h>

// Up 1 KB, down 64 B. Both sizes are template parameters: nothing is allocated.
RttChannel<1024, 64> rtt;

// Once, at run time, before the host attaches.
rtt.Start();

// Plug it into the console: Write is the output, Read the input (-1 when empty).
System::SetWriteHandler([](const char* text, size_t length) {
	rtt.Write(text, length);
});
System::SetReadHandler([]() -> int {
	return rtt.Read();
});
```

## Control block

The block is in RAM and 4-byte aligned. It is written by `Start()` in two steps: `BuildControlBlock()` sets the counts and the descriptors, then `PublishControlBlock()` writes the id. The id is the last thing written, so a host that finds the id finds a complete block.

| Field | Type | Contents |
|---|---|---|
| `id` | `char[16]` | `SEGGER RTT`, padded with zeros |
| `maxUpBuffers` | `int32` | 1 |
| `maxDownBuffers` | `int32` | 1 |
| `up[0]` | descriptor | the up buffer |
| `down[0]` | descriptor | the down buffer |

Each descriptor has six 32-bit words (on the target): `name`, `buffer`, `size`, `writeOffset`, `readOffset`, `flags`. The name is `Terminal`. The flags of the up buffer hold the full-buffer behaviour (0 skip, 1 trim); the down buffer has 0.

## Directions

- **Up (target to host).** The target writes the bytes at `writeOffset`, stores them, then advances `writeOffset` after a release fence. The host reads from its `readOffset` up to `writeOffset` and advances `readOffset`.
- **Down (host to target).** The host writes the bytes at its `writeOffset` and advances it. The target reads the byte at `readOffset` and advances `readOffset`. `Read()` returns -1 when the two offsets are equal.

A buffer keeps one byte free, so `writeOffset` equal to `readOffset` means empty and a buffer of N bytes holds N - 1.

## Full buffer

| Behaviour | Flag | When the write does not fit |
|---|---|---|
| `RttFullBehaviour::skip` | 0 | The whole write is dropped. Nothing is stored and `writeOffset` does not move. |
| `RttFullBehaviour::trim` (default) | 1 | The bytes that fit are stored, the rest of the write is dropped. |

The third mode of the SEGGER format, which blocks the target until the host reads, is not implemented. A target that must not drop bytes must use a larger buffer.

## Limits

- Channel 0 only: one up and one down buffer. The control block has room for one of each.
- `Write` and `Read` never block and never allocate.
- Before `Start()`, `Write` does nothing and `Read` returns -1.
- `Write` is not reentrant with itself: call it from one context, or inside a critical section, when two contexts can write. The offsets are single-writer for each direction.

## Host side

A reader takes the bytes from `readOffset` up to `writeOffset`, wrapping at the size, and then writes `readOffset`. A writer stores bytes at its `writeOffset` and then writes that offset. The tests in `Common/Protocols/Rtt/.test/` simulate both sides against the same struct.
