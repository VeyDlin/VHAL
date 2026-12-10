# WebSocketServer

The server side of WebSocket (RFC 6455 4 and 5): the answer to an opening handshake, and the connection that follows it. The two parts are `WebSocketHandshake` and `WebSocketConnection`. Both run over an accepted `SocketAdapter`, so the same code serves a host test, an ESP32 or an STM32 with a TCP/IP stack behind the adapter. The frame rules come from [WebSocketFrame](WebSocketFrame.md).

Headers:

- `#include <Protocols/Network/WebSocket/WebSocketHandshake.h>`
- `#include <Protocols/Network/WebSocket/WebSocketConnection.h>`

Neither part uses a heap, exceptions or `std::function`.

## Table of Contents

- [Overview](#overview)
- [Handshake](#handshake)
- [Connection](#connection)
- [Messages](#messages)
- [Close and Failures](#close-and-failures)
- [Busy and Failed Writes](#busy-and-failed-writes)
- [Threading](#threading)
- [Snippets](#snippets)
- [Tests](#tests)

## Overview

```
accepted SocketAdapter&
  -> WebSocketHandshake::Answer(socket, request, supported, selected)   101, 400 or 426
  -> WebSocketConnection<MaxMessageSize> connection(socket, clock, closeTimeoutMs, writeTimeoutMs)
  -> loop: connection.Process()   reads what is there, never waits
  -> SendText / SendBinary / SendPing / Close   write unmasked frames
```

The HTTP server parses the request and fills `WebSocketHandshake::Request` with string views. The handshake does not depend on the HTTP server's types.

## Handshake

`WebSocketHandshake::Request` holds `method`, `httpVersion`, `upgrade`, `connection`, `version`, `key` and `protocol` (Sec-WebSocket-Protocol, a comma-separated list). An absent header is an empty view.

`Answer(socket, request, supportedProtocols, selectedProtocol)` checks the request and writes one answer:

| Verdict | Bytes written | Returns |
|---------|---------------|---------|
| Valid | `101 Switching Protocols` with `Sec-WebSocket-Accept` (RFC 6455 4.2.2), and `Sec-WebSocket-Protocol` when a protocol matches | `ok` |
| Malformed | `400 Bad Request`, `Connection: close` | `invalidData` |
| Another version | `426 Upgrade Required` with `Sec-WebSocket-Version: 13` (RFC 6455 4.4) | `notSupported` |
| Write fails | nothing more | the socket's error |

The checks are: method `GET`, version `HTTP/1.1`, `Upgrade` contains `websocket`, `Connection` contains `upgrade` (case-insensitive, as token lists), a `Sec-WebSocket-Version` (absent is 400, any value but 13 is 426), and a key that is the Base64 of 16 bytes. `selectedProtocol` is set to the first protocol of the client's list that appears in `supportedProtocols`, or to the empty view.

`Validate(request)` gives the verdict without writing.

The `supportedProtocols` views must outlive the connection.

## Connection

`WebSocketConnection<MaxMessageSize>` is a class template: `MaxMessageSize` is the largest message the server accepts, in payload bytes. The constructor takes the socket, a clock (`Callback::Function<uint32()>`, milliseconds), the close timeout and the write timeout. For example `WebSocketConnection<4096>` with a 5 s close timeout and a 1 s write timeout:

```text
WebSocketConnection<4096> connection(socket, clock, 5000, 1000);
```

`Process()` reads once without waiting, and handles every complete frame it read. It returns `ok` when bytes were read, `timeout` when none were available, `connectionClosed` when the connection has ended, and `noConnection` after that. The caller decides how long to wait between calls.

Client frames must be masked; the connection unmasks them in place, in parts, as they arrive. Server frames are not masked.

## Messages

A message is not buffered. `onMessage(piece, text, first, last)` receives its pieces in order, as the reads deliver them:

- `piece` is valid only while the callback runs;
- `text` is true for a text message, which is UTF-8 checked across its fragments, and an invalid byte closes the connection with 1007 before that piece is handed on;
- `first` is set on the first piece of the message, `last` on its final piece;
- an empty message is one empty piece with both flags set.

A message whose declared length makes it larger than `MaxMessageSize` (counting the fragments before it) closes with 1009 when its header arrives. The payload is never read into a buffer.

Pings are answered with a pong that carries the same payload. Pongs are ignored. Control frames carry at most 125 bytes and are never fragmented.

`SendText` checks that the text is UTF-8 (`invalidParameter` otherwise). `SendPing` takes at most 125 bytes. Sends are not fragmented.

## Close and Failures

`Close(code)` starts the closing handshake with a code that `IsSendableCloseCode` accepts. The peer's close frame, read by `Process()`, is answered with the same code, and then the socket closes. `onClose(code)` runs once when the connection ends, with the peer's code. If the peer never answers, the socket closes after `closeTimeoutMs` with 1006.

A peer's close frame is echoed with its code, or without one when it had none (1005 is reported then). A malformed close payload (one byte, a code that is not sendable, a reason that is not UTF-8) is answered with 1002 or 1007 and the connection ends at once.

A protocol failure (1002 for a frame that breaks RFC 6455, 1007 for invalid text, 1009 for a message over `MaxMessageSize`) sends its close frame and then keeps reading and dropping the bytes that arrive. The connection closes when the peer ends the stream, or when `closeTimeoutMs` passes; `onClose` then reports the failure's code. Closing at once would leave unread bytes in the socket, which the kernel answers with a reset, and the peer would lose the close frame (RFC 6455 7.1.1).

Once a close has started, no message is handed on and no pong is sent.

## Busy and Failed Writes

The socket has no non-blocking write (see [SocketAdapter](../../../../Periphery/Adapter/SocketAdapter.md)): a write waits up to the I/O timeout for the socket to take the bytes. So:

- `busy` is returned when the socket itself reports `busy` for the frame. Nothing was sent, and the connection stays open.
- A write that fails, or times out part way, may have sent part of a frame. The connection then ends with 1006 and the send returns the socket's error.

A connection that must never wait on a full socket needs a socket whose write returns `busy` when the buffer is full. The host port does not do that yet.

## Threading

One task drives `Process()` and the send calls. The connection is not thread-safe, and it does not own the socket: the caller accepts the socket, and the connection closes it when the connection ends.

## Snippets

Answering an upgrade and serving the connection until it ends:

```cpp
#include <Protocols/Network/WebSocket/WebSocketConnection.h>
#include <Protocols/Network/WebSocket/WebSocketHandshake.h>
#include <array>
#include <span>
#include <string_view>

uint32 MillisecondsNow();


// Answers the upgrade on an accepted socket, then serves the connection until it ends. Each text message is answered with "ok".
void Serve(SocketAdapter& socket, const WebSocketHandshake::Request& request) {
	std::string_view selected;
	const std::array<std::string_view, 1> supported = { "chat" };
	if (WebSocketHandshake::Answer(socket, request, supported, selected) != ResultStatus::ok) {
		return;
	}

	WebSocketConnection<4096> connection(socket, []() {
		return MillisecondsNow();
	}, 5000, 1000);
	connection.onMessage = [&connection](std::span<const uint8>, bool text, bool, bool last) {
		if (text && last) {
			connection.SendText("ok");
		}
	};

	ResultStatus status = ResultStatus::ok;
	while (status != ResultStatus::connectionClosed && status != ResultStatus::noConnection) {
		status = connection.Process();
	}
}
```

## Tests

`TestHandshake` checks the RFC 6455 example key and accept value, the case and token-list rules, the subprotocol choice, each refusal (400 and 426), and a failed write. `TestConnection` runs the connection over a scripted socket: masked frames in, unmasked frames out, fragments, UTF-8 across fragments, pings, both close directions and the close timeout, every refusal, the sends, a busy socket and a failed write. `TestLoopback` runs the repo's `WebSocketClient` against this server over the host socket port on 127.0.0.1, with the refusals sent on a raw socket.
