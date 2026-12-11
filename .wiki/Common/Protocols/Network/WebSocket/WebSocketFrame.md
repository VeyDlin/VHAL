# WebSocketFrame

The frame codec of RFC 6455 section 5. The client ([WebSocketClient](README.md)) and the server side of a connection ([WebSocketServer](WebSocketServer.md)) both use it, so each frame rule is written once.

Header: `#include <Protocols/Network/WebSocket/WebSocketFrame.h>`

The codec holds no socket and no buffer. A caller feeds the bytes it read to a `Reader`, and writes the bytes that `EncodeHeader` returns. It needs no heap and no exceptions.

## Table of Contents

- [Opcodes and Headers](#opcodes-and-headers)
- [Reading a Header](#reading-a-header)
- [Writing a Header](#writing-a-header)
- [Masking](#masking)
- [UTF-8 and Close Codes](#utf-8-and-close-codes)
- [Snippets](#snippets)
- [Tests](#tests)

## Opcodes and Headers

`WebSocketFrame::Opcode` holds the six opcodes of RFC 6455 5.2: `continuation`, `text`, `binary`, `close`, `ping` and `pong`. A header with any other value is a protocol error.

`WebSocketFrame::Header` holds `fin`, `opcode`, `masked`, `payloadLength` (up to 2^63 - 1) and the 4-byte `mask`.

`kMaxHeaderSize` is 14: the 2 fixed bytes, an 8-byte length and the masking key. `kMaxControlPayload` is 125 (RFC 6455 5.5). `IsControl(opcode)` is true for close, ping and pong.

## Reading a Header

`Reader` takes header bytes incrementally. Construct it with the role of the stream:

- `Reader(true)` for a server, which reads masked client frames;
- `Reader(false)` for a client, which reads unmasked server frames.

`Feed(data, status)` consumes bytes and returns how many it used. It stops at the end of the header, so the payload that follows stays with the caller. `status` is:

| Status | Meaning |
|--------|---------|
| `incomplete` | All bytes were used; more header bytes are needed. |
| `complete` | `GetHeader()` holds the header. The caller reads the payload, then calls `Feed` again for the next header. |
| `protocolError` | The header breaks RFC 6455. The close code is 1002. |

The reader checks, in order: reserved bits, the mask bit against the role, the opcode, the control-frame rules (final and at most 125 bytes), the fragmentation sequence (a continuation needs a message open, and a new data frame cannot start while one is open), and the length encoding (the shortest form, and a clear 64-bit most significant bit). `IsMessageInProgress()` is true between a non-final data frame and the final frame of its message.

Every split of the bytes gives the same header. The reader is tested one byte per `Feed`.

## Writing a Header

`EncodeHeader(output, header)` writes the header into `output` and returns its size (2, 4 or 10 bytes, plus 4 when `masked` is set). It returns 0 when `output` is smaller than the header. `GetHeaderSize(payloadLength, masked)` gives the size without writing.

Server frames are not masked, so a server writes `masked = false`. A client writes `masked = true` with a fresh key in `mask`, and masks the payload with `ApplyMask`.

## Masking

`ApplyMask(data, mask, offset)` XORs the payload with the key (RFC 6455 5.3). It is its own inverse. `offset` is the position of `data[0]` in the whole payload, so a payload read in parts is unmasked in order.

## UTF-8 and Close Codes

`IsValidUtf8(text)` checks a complete text (RFC 3629 ranges, no surrogates, no overlong forms). `Utf8Checker` checks it incrementally: `Feed(byte)` returns false at the first invalid byte, and `Complete()` is true when no character is left open. A text message is checked across its fragments with one checker.

`IsSendableCloseCode(code)` is true for the registered codes a peer may send (1000 to 1003, 1007 to 1014) and for the private range 3000 to 4999. It is false for 1004, 1005, 1006, 1015 and the codes below 1000.

## Snippets

Reading the first frame of a client's bytes, and encoding a server's text header:

```cpp
#include <Protocols/Network/WebSocket/WebSocketFrame.h>
#include <span>

// The payload length of the first frame in bytes that a client sent, or 0 when they are not a complete header.
uint64 FirstFramePayloadLength(std::span<const uint8> bytes) {
	WebSocketFrame::Reader reader(true);
	WebSocketFrame::Reader::Status status = WebSocketFrame::Reader::Status::incomplete;
	reader.Feed(bytes, status);
	if (status != WebSocketFrame::Reader::Status::complete) {
		return 0;
	}

	return reader.GetHeader().payloadLength;
}


// The header of an unmasked, final text frame of this payload length. Returns the header size, or 0 when output is too small.
size_t EncodeTextHeader(std::span<uint8> output, uint64 payloadLength) {
	WebSocketFrame::Header header;
	header.fin = true;
	header.opcode = WebSocketFrame::Opcode::text;
	header.payloadLength = payloadLength;
	return WebSocketFrame::EncodeHeader(output, header);
}
```

## Tests

`TestFrameCodec` checks the encodings against bytes written out from RFC 6455 5.7, reads every length form split at every byte, rejects each protocol error (reserved bits, mask mismatch, unknown opcodes, fragmented and long control frames, non-minimal lengths, sequence errors), and checks masking, UTF-8 and the close codes. The folder's size row `FrameProbe` measures the codec alone.
