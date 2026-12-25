# WebSocketServer

The server side of WebSocket (RFC 6455 4 and 5): the answer to an opening handshake, and the connection that follows it. The two parts are `WebSocketHandshake` and `WebSocketConnection`. Both run over an accepted `SocketAdapter`, so the same code serves a host test, an ESP32 or an STM32 with a TCP/IP stack behind the adapter. An accepted [SocketPort](../TcpIp/SocketPorts.md#socketlistenerport) of the TCP/IP stack of VHAL is one such socket. The frame rules come from [WebSocketFrame](WebSocketFrame.md).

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
- [Route and Sessions](#route-and-sessions)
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

## Route and Sessions

`WebSocketServer<MaxSessions, MaxMessageSize>` (`WebSocketServer.h`) is a fixed pool of sessions. Each session is a `WebSocketConnection<MaxMessageSize>` built in one of the `MaxSessions` slots, so the pool uses no heap. `WebSocketUpgrade<Server>` (`WebSocketRoute.h`) is the handler of a WebSocket route of an [HttpServer](../Http/HttpServer.md): it answers the upgrade through the exchange, then puts the socket into the pool. The application then addresses each session by its id, in the same loop as the HTTP server.

Headers:

- `#include <Protocols/Network/WebSocket/WebSocketServer.h>`
- `#include <Protocols/Network/WebSocket/WebSocketRoute.h>`

A WebSocket route is declared in a route set with `KeepWebSocketHandshakeHeaders()`, which keeps the five request headers that the handshake reads (Upgrade, Connection, Sec-WebSocket-Key, Sec-WebSocket-Version and Sec-WebSocket-Protocol). Keeping is per route set, so the other routes of the set capture these headers too: the capture limit of the HTTP server must hold them.

```text
WebSocketServer<2, 1024>  sessions;      static storage, one per endpoint
HttpRouteSet<...>         Routes         KeepWebSocketHandshakeHeaders(builder.Get(...).Get("/ws", &WebSocketUpgrade<sessions>))
HttpServer<Routes, ...>   server         Process() accepts and steps the HTTP connections
WebSocketServer::Process() sessions      steps every session, and frees the slot of each one that ended
```

### The upgrade

`WebSocketUpgrade<Server>` answers the upgrade on the exchange, so the response deadline and the completeness rules of the HTTP server apply to it:

| Verdict | Bytes written | Socket |
|---------|---------------|--------|
| Valid, a session slot is free | `101 Switching Protocols` with `Sec-WebSocket-Accept`, and `Sec-WebSocket-Protocol` when a protocol matches | taken over, and adopted as a session |
| Malformed, or the request carries bytes after its head | `400 Bad Request` (no 101) | kept by the HTTP server |
| Another version than 13 | `426 Upgrade Required` with `Sec-WebSocket-Version: 13` | kept by the HTTP server |
| Valid, but every session slot is in use | `503 Service Unavailable` (no 101) | kept by the HTTP server |

The 400 and 426 answers use the handshake's checks (`WebSocketHandshake::Validate`). The accept value and the protocol choice come from `WebSocketHandshake::AcceptValue` and `ChooseProtocol`, which are public.

### The session pool

| Member | Meaning |
|--------|---------|
| `SetSupportedProtocols(span)` | The subprotocols the server accepts, most preferred first. The views must outlive the server |
| `SetTimeouts(closeMs, writeMs)` | The wait for the peer's close frame (5000 ms by default) and the wait of each write (1000 ms by default) |
| `HasFreeSession()` | True when an upgrade would find a slot. A session that has ended counts as free |
| `Adopt(socket, protocol)` | Puts an open, taken-over socket into a free slot and runs `onOpen`. `busy` when no slot is free. The route calls it |
| `Process()` | Steps every open session once, and frees the slot of each session that has ended. Returns true when a session took bytes or ended: more may be left then |
| `SendText(id, text)`, `SendBinary(id, data)` | Sends to one session. `invalidParameter` for an id that is not that of a live session |
| `Close(id, code)` | Starts the close handshake of one session |
| `IsOpen(id)` | True when the id is that of a live session whose connection is open |
| `Broadcast(text)`, `BroadcastBinary(data)` | Sends to every open session. Every session is tried, and the result is the first failure, or `ok` |

The callbacks receive the id of their session, and are set on the pool object:

```text
onOpen(WebSocketSessionId id, std::string_view protocol)   after the 101 was written
onMessage(WebSocketSessionId id, piece, text, first, last)  the pieces of a message, as WebSocketConnection gives them
onClose(WebSocketSessionId id, uint16 code)                once, when the session ends
```

### Session ids

A `WebSocketSessionId` holds the slot of the session and the generation the slot got when the session was adopted. Generation 0 belongs to no session. A slot that is reused gets a new generation, so the id of a session that has ended is refused with `invalidParameter`, even when its slot holds another session.

### Ends and sockets

A session ends when its connection ends: the peer closes, a protocol failure is found, a write fails or waits past its timeout, or the close handshake times out. The connection then closes its socket, which frees the listener's pool slot of that socket, and `onClose` runs. The slot of the pool is freed by the next `Process()`. A stalled peer therefore costs one write timeout, and then its session and its socket are gone.

### Limits

- `MaxSessions` is at most 255 (a slot is a `uint8`). Each slot holds one connection, which holds a 256-byte receive buffer and a 125-byte control buffer.
- The listener's pool must hold the sessions and the HTTP connections together: a session keeps its listener slot until its socket closes.
- A route set keeps at most eight headers, and the handshake takes five of them.
- The pool uses no heap, no exceptions and no `std::function`. A callback is a `Callback::Function` of two pointers, so a callback captures one or two pointers.

### Route example

One HTTP route and one WebSocket route, with the callbacks of the sessions. The block is compiled by the snippet check.

```cpp
#include <Adapter/SocketListenerAdapter.h>
#include <Protocols/Network/Http/HttpExchange.h>
#include <Protocols/Network/Http/HttpRoutes.h>
#include <Protocols/Network/Http/HttpServer.h>
#include <Protocols/Network/WebSocket/WebSocketRoute.h>
#include <Protocols/Network/WebSocket/WebSocketServer.h>
#include <span>
#include <string_view>


// The sessions of the endpoint: two at a time, with messages up to 1 KiB.
WebSocketServer<2U, 1024U> sessions;


void Status(HttpExchange& exchange) {
	exchange.Respond(200U, "ok");
}


void OnOpen(WebSocketSessionId id, std::string_view) {
	sessions.SendText(id, "hello");
}


// Echoes each complete message to the session that sent it.
void OnMessage(WebSocketSessionId id, std::span<const uint8>, bool, bool, bool last) {
	if (last) {
		sessions.SendText(id, "ok");
	}
}


void OnClose(WebSocketSessionId, uint16) {
}


void Setup() {
	static constexpr std::string_view Protocols[] = { "chat" };
	sessions.SetSupportedProtocols(Protocols);
	sessions.onOpen = &OnOpen;
	sessions.onMessage = &OnMessage;
	sessions.onClose = &OnClose;
}


using Routes = HttpRouteSet<[]() {
	return KeepWebSocketHandshakeHeaders(HttpRouteBuilder()
		.Get("/status", &Status)
		.Get("/ws", &WebSocketUpgrade<sessions>));
}>;


using Server = HttpServer<Routes, 3U, 128U, 128U>;


// One pass of the device loop: the HTTP connections, then the sessions. False when both had nothing to do, so the loop may sleep.
bool Loop(Server& server) {
	bool served = server.Process();
	return sessions.Process() || served;
}
```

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

`TestWebSocketRoute` (in the Http test folder) runs the route over the host port: the handshake and its echo, fragments with every byte split, two sessions with a broadcast, the refusals, a stale id, a close from each side, a stalled peer and the slot return at the listener's limit.
