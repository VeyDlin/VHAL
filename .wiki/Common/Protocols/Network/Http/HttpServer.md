# HTTP server: HttpServer

A header-only HTTP/1.0 and HTTP/1.1 server over a `SocketListenerAdapter`. The application calls `Process()` from its loop. The server accepts a connection, reads and parses the request, routes it to a handler, and steps every open connection once. It never waits for input and uses no heap. The client is on the [HttpClient and ServerSentEvents](Readme.md) page. Over the TCP/IP stack of VHAL the listener is a [SocketListenerPort](../TcpIp/SocketPorts.md#socketlistenerport), with an example of the server.

Header: `#include <Protocols/Network/Http/HttpServer.h>`

## Scope

| In | Out |
|----|-----|
| HTTP/1.0 and HTTP/1.1 requests on connections from a `SocketListenerAdapter` | HTTP/2 and later, TLS termination by the server |
| Methods GET, HEAD, POST, PUT, DELETE, OPTIONS | Other methods (answered 501) |
| Path patterns with `{name}` parameters, and query values read as raw text | Percent-decoding of paths, parameters and query values |
| Request bodies by `Content-Length`, delivered in pieces to a receiver | Chunked request bodies (answered 501), body storage |
| Responses by `Content-Length`, by chunked coding (HTTP/1.1), or as a body that ends at the close (HTTP/1.0 `StartChunked`); HEAD bodies suppressed | Content encoding (compression), cookies, sessions, multipart |
| Keep-alive connections, one request at a time per connection | Takeover of a connection that has pipelined bytes or a request body |
| Protocol upgrade by `TakeOver()` after a 101 response | Any upgraded protocol: the handler implements it |
| An answer written after the request body, or later, by a step (`RespondLater`) | A response spread over several steps |
| A fixed number of connection slots | Heap, threads, async I/O |

## The types

| Type | Header | Role |
|------|--------|------|
| `HttpServer<Routes, MaxConnections, LineBytes, CaptureBytes, WriteBufferBytes>` | `HttpServer.h` | The server. The application creates one over a listener and calls `Process()`. `WriteBufferBytes` is optional, 256 by default |
| `HttpRouteSet<Build>` | `HttpRoutes.h` | The route table, built at compile time from a captureless lambda. Provides `Match()` and `KeptHeaders()` |
| `HttpExchange` | `HttpExchange.h` | One request and its response. The handler receives it and reads the request through it |
| `HttpRequestParser<LineBytes, CaptureBytes>` | `HttpRequestParser.h` | Reads the request line and the header fields. The server uses it for each connection; the application does not call it |

## Route table

A route set is written as a captureless lambda that returns an `HttpRouteBuilder`. The builder is a constant expression, so the trie is built by the compiler.

```cpp
#include <Protocols/Network/Http/HttpServer.h>
#include <string_view>

void ShowDevice(HttpExchange& exchange) {
    std::string_view id;
    if (exchange.Parameter("id", id)) {
        exchange.Respond(200U, id);
    }
}

using Routes = HttpRouteSet<[]() {
    return HttpRouteBuilder()
        .Get("/devices/{id}", &ShowDevice)
        .Keep("Content-Type");
}>;

void Serve(SocketListenerAdapter& listener) {
    HttpServer<Routes, 2U, 256U, 128U> server(listener);
    server.SetTimeouts(5000U, 5000U);
    server.Process();
}
```

Rules for the patterns:

- A pattern starts with `/`. Its segments are split by `/`.
- A segment `{name}` is a parameter. It matches one non-empty segment of the path. Every other character is literal and case-sensitive.
- A parameter is a whole segment. `{}` and `{a}b` are refused at compile time.
- A parameter name is unique within its pattern.
- The trailing slash is significant: `/docs` and `/docs/` are different patterns.
- The same method and pattern twice is refused at compile time. So is one method with two patterns that reach the same trie node, such as `/a/{x}` and `/a/{y}`.
- A builder holds at most 32 routes and 8 kept headers. More is refused at compile time.

`Keep(name)` names a request header that the server captures for every route. Only the kept headers can be read with `HttpExchange::Header()`. Names compare ASCII case-insensitively, and a name kept twice is kept once.

Matching: the path is the target without its query. The trie is searched depth first, a literal child before a parameter child. A HEAD request takes the HEAD route of the path, or else the GET route of the same path.

## Handler contract

- A handler is a plain function, `void (*)(HttpExchange& exchange)`. It has no captures; it runs inside `Process()`, on the caller's thread.
- It writes the response through the exchange, or writes none, or leaves the answer to a step with `RespondLater()` (see Answer later). A response that is started but not complete when the handler returns closes the connection, with nothing more written (see Completeness).
- If the handler returns with no response started, the server answers 400 when the bad-request flag is set (a `ReadParameter()` or `ReadQuery()` call failed) and 500 otherwise. A deferred answer follows the same flag: after each run of the step, a run that leaves the flag set and no response started gets 400 at once (see Answer later).
- `ReadParameter()` and `ReadQuery()` parse an integer with `ParseInteger`. A missing or non-numeric value sets the flag and returns false.
- A body receiver is set with `ReceiveBody()`. It is called in `Process()` for each piece of the body, after the handler returns. Without a receiver the body is discarded.

```cpp
void SetDevice(HttpExchange& exchange) {
    uint32 channel = 0U;
    if (!exchange.ReadParameter("channel", channel)) {
        return;
    }

    exchange.Respond(204U);
}
```

## Response writer

The writer gathers the parts of a response and writes them with as few socket writes as it can (see Gathering). The calls must come in this order:

1. `Begin(status)`: once, first. It writes the status line with the request's HTTP version.
2. `AddHeader(name, value)`: zero or more, only between `Begin` and the header block end. The name must not be empty, and neither name nor value may hold CR, LF or NUL.
3. Exactly one of `StartBody(contentLength)`, `StartChunked()` or `EndHeaders()`.
4. After `StartBody`: `WriteBody(piece)` until the announced length is written, then `FinishBody()`.
5. After `StartChunked`: `WriteBody(piece)` writes one chunk per call (an empty piece writes nothing), then `FinishBody()` writes the last chunk. On HTTP/1.0 the body is written raw (see Streaming).
6. After `EndHeaders`: no framing header and no `Connection` header is written. Use it for 101 and for responses with no body. `FinishBody()` is refused here.

`Respond(status, body)` does steps 1, 3 (`StartBody`), 4 and `FinishBody` in one call. It takes `std::span<const uint8>` or `std::string_view`.

`StartBody` adds a `Connection` header from the request: `close` for a request that is not keep-alive, `keep-alive` for an HTTP/1.0 keep-alive request, and nothing for an HTTP/1.1 keep-alive request. `StartChunked` adds the same header on HTTP/1.1, and `Connection: close` on HTTP/1.0 (see Streaming).

A 1xx and a 204 have no body. `Respond(204U)` and `StartBody(0)` leave out `Content-Length` for them, as RFC 9110 section 8.6 asks. `StartBody()` with a length and `StartChunked()` return `invalidParameter`.

A call in the wrong order returns `invalidParameter` and writes nothing. A data refusal returns `invalidData`: a body longer than the announced length, a body finished before its length, and any call after `TakeOver()`.

`Begin()` accepts only the statuses that have a reason phrase: 100, 101, 200, 201, 204, 304, 400, 404, 405, 408, 414, 431, 500, 501 and 505. Any other status returns `invalidParameter`.

`BeginWithReason(status, reason)` writes the status line with a reason phrase that the caller gives, for a status of three digits that the table lacks. The WebSocket route answers 426 and 503 with it. The phrase must hold no CR, LF or NUL. The state checks are those of `Begin()`.

### Gathering

The parts of a response wait in a buffer of `WriteBufferBytes` bytes, which the server owns. A part that fits into the free room is copied. A smaller part than the buffer that does not fit fills it, the buffer is written, and the rest of the part is copied. A part of the buffer's size or more is written on its own, from the caller's memory, after the bytes that wait. So a small answer, head and body, goes out in one socket write, a body that comes in small pieces goes out in writes of the whole buffer, and a large piece of a body is not copied. A buffer of 1460 bytes gives whole segments on Ethernet. The gathered bytes are written when the response is complete, at the end of the header block (`EndHeaders()`), before `100 Continue`, before a takeover, and at `Flush()`.

`Flush()` writes the gathered bytes now, for a handler that streams within one call. It returns `ok` when nothing is gathered. After a failed write it returns the first error, as every later write does. It returns `invalidData` after `TakeOver()`.

- `WriteBufferBytes` is the fifth template parameter, 256 by default. 0 writes each part at once, with no buffer.
- One buffer serves all connections of the server, because a handler, and each run of a deferred step, runs alone inside `Process()`.
- A response that is left incomplete loses the bytes it has gathered: the connection closes without them (see Completeness).
- A write error that appears at a flush is the response's error. The connection closes, as for any failed write.

### Streaming

`StartChunked()` is for a body whose length is not known when the headers are sent.

- HTTP/1.1: the response gets `Transfer-Encoding: chunked` and the `Connection` header of the request. Each `WriteBody` piece is one chunk, and `FinishBody()` writes the last chunk.
- HTTP/1.0: the response gets no `Transfer-Encoding`. It gets `Connection: close` instead, and the body is written raw. The body ends when the connection closes. `FinishBody()` writes no final chunk, and the server closes the connection after the response.

### Completeness

`ResponseComplete()` is true when:

- a takeover happened;
- the header block has ended and the body is finished: a fixed body has written its full length, or a chunked body has written its final chunk;
- or the response has no body: status 1xx other than 101, 204, 304, or any HEAD response. A 101 is complete only by a takeover.

Any other incomplete response closes the connection, even for a keep-alive request. After the handler returns, an unfinished response closes the connection without writing anything more, and the bytes it has gathered are dropped. A header block that has ended (`EndHeaders()`) is written at once, so its head is out even when the response is incomplete.

## TakeOver

`TakeOver()` hands the connection to the handler. It is valid only after `EndHeaders()`, so in practice after a 101 response.

- `CanTakeOver()` is false when `TakeOver()` would refuse for the request's bytes, so a handler can answer before it writes a 101.
- It returns `invalidParameter` when called before `EndHeaders()`.
- It returns `invalidData`, and the connection stays with the server, when the request carried bytes after its head in the same read, or when the request has a body (a non-zero `Content-Length`). A body that has not arrived yet counts too.
- The head of the 101 is written before the handover. When that write fails, `TakeOver()` returns the write error, the socket stays with the server, and the connection closes.
- A refused 101 closes the connection, since the response is then incomplete.
- When it succeeds, the server stops reading, writing and closing the connection, and forgets its own slot. `Socket()` returns the connection for the new owner. The listener's pool slot is free for `Accept()` again only when the new owner calls `Close()` on the socket.

## Answer later

`RespondLater(step, abandoned, waitMs)` lets a handler return before its answer exists. The handler writes nothing, and calls `RespondLater` as its last call. The server then does the following, in this order:

1. It reads the rest of the request body. Each piece restarts the request timeout. The upload limit, set by `SetUploadTimeoutMs(uploadMs)` (120000 ms by default), runs from the first byte of the request to its last body byte, and no piece restarts it: past it the server answers 408, runs `abandoned` and closes. A piece that arrives in the same `Process()` call in which the limit passes does not save the request. A body that stalls for the request timeout gets 408 too.
2. When the body is complete, it runs `step` at once. For an HTTP/1.1 request with `Expect: 100-continue` whose body bytes did not come in the same read as the head, the server writes `HTTP/1.1 100 Continue` when the handler returns, so the client sends the body.
3. While the step has not started a response, the server runs it again at each `Process()` call. Each run gets the response deadline of the server. A run that leaves the bad-request flag set (a `ReadParameter()` or `ReadQuery()` call failed) and starts no response gets 400 at once: the server runs `abandoned`, then writes 400, and the step does not run again.
4. When `waitMs` has passed since the body was complete (0 means the response deadline), the server runs `abandoned`, then writes 500.

While the step has not answered, the server reads nothing from that connection, and neither the idle nor the request timeout applies to it. The upload limit does not apply to the wait either.

A handler that can take only a certain body size checks `ContentLength()` before it calls `RespondLater()`, so that it does not wait for a body it must refuse. A client that leaves while the step waits is noticed only when the answer is written, because the server does not read the connection in that time.

The step writes its whole response in the run that starts it. A response that is not complete when the step returns closes the connection, so a step cannot stream a response over several runs.

`step` and `abandoned` are `Callback::Function` objects, like the other callbacks. They may capture only pointers to objects that outlive the request, such as static objects. The locals of the handler are gone when it returns.

- `RespondLater` returns `invalidParameter` after `Begin()`, after `TakeOver()`, when it has already been accepted, and for an empty `step`. Once it has been accepted, the handler's own writes return `invalidParameter` too.
- `abandoned` runs exactly once when the request ends without an answer from the step: a read error, a close by the client, a 408 (the request timeout or the upload limit), a failed write of `100 Continue`, the wait limit (500), a bad-request flag left set by a run of the step (400), or a slot that the server finds closed. It never runs after the step has started a response. When the server answers in place of the step, `abandoned` runs before that answer; in every case it runs before the slot is reused.
- Pipelining: bytes that follow the request in the same read are parsed only when the step's first run answers, either with its own response or with the 400 of the bad-request flag. Otherwise they are dropped, the response carries `Connection: close`, and the connection closes after the response.

A firmware upload streams its body into a writer, and answers after the last byte:

```cpp
#include <Protocols/Network/Http/HttpServer.h>
#include <Utilities/DataTypes.h>
#include <span>
#include <string_view>

// The writer of the image. Its bytes go in order. The object has static storage, and the callbacks use it by name.
class ImageWriter {
public:
    void Write(std::span<const uint8> piece) {
        size += static_cast<uint32>(piece.size());
    }

    void Discard() {
        size = 0U;
    }

    uint32 Size() const {
        return size;
    }

private:
    uint32 size = 0U;
};

ImageWriter image;

// Each piece of the body goes to the writer while the request is read.
void UploadPiece(std::span<const uint8> piece) {
    image.Write(piece);
}

// Runs once the whole body has arrived.
void UploadAnswer(HttpExchange& exchange) {
    exchange.Respond(204U);
}

// The upload did not finish, so the partial image is dropped.
void UploadAbandoned() {
    image.Discard();
}

void UploadHandler(HttpExchange& exchange) {
    exchange.ReceiveBody(&UploadPiece);
    exchange.RespondLater(&UploadAnswer, &UploadAbandoned, 10000U);
}
```

A command starts in the handler, and the step asks at each server step whether its result is there:

```cpp
#include <Protocols/Network/Http/HttpServer.h>
#include <Utilities/DataTypes.h>
#include <string_view>

// A command that the device runs on its own. Start() begins it. The device's own task calls Finish() when it is done.
class SelfTestCommand {
public:
    void Start() {
        ready = false;
    }

    void Finish() {
        ready = true;
    }

    bool Ready() const {
        return ready;
    }

private:
    bool ready = false;
};

SelfTestCommand selfTest;

// Answers nothing until the result is there.
void SelfTestStep(HttpExchange& exchange) {
    if (!selfTest.Ready()) {
        return;
    }

    exchange.Respond(200U, "passed");
}

// Starts the command, and leaves the answer to the step. A command that is not done after 60 s gets 500.
void SelfTestHandler(HttpExchange& exchange) {
    selfTest.Start();
    exchange.RespondLater(&SelfTestStep, nullptr, 60000U);
}
```

## Timeouts and defaults

| Timeout | Default | Set by | Meaning |
|---------|---------|--------|---------|
| Idle | 5000 ms | `SetTimeouts(idleMs, requestMs)` | A connection with no request in progress that gets no bytes for this long is closed without a response |
| Request | 5000 ms | `SetTimeouts(idleMs, requestMs)` | A request not complete this long after the step that read its first byte is answered 408 and closed, unless a response has started. For a request with a deferred answer (`RespondLater`), each body piece restarts this count |
| Upload | 120000 ms | `SetUploadTimeoutMs(uploadMs)` | For a request with a deferred answer: the time from its first byte to its last body byte. No piece restarts it. Past it the request is answered 408 and closed, as for the request timeout. It does not apply to the wait for the step. A limit of 0 does not switch it off: a request with a deferred answer whose body is not complete after its head gets 408 at the next `Process()` call |
| Wait limit | the response deadline | `RespondLater(step, abandoned, waitMs)` | From the end of the body to the answer of the step. When it passes, `abandoned` runs and the server answers 500. A `waitMs` of 0 takes the response deadline |
| Response deadline | 2000 ms | `SetResponseDeadlineMs(deadlineMs)` | The time from the start of a handler or a step run to the end of its response. Each write of the response waits at most for the time left |
| Generated response | the response deadline | `SetResponseDeadlineMs(deadlineMs)` | A response the server makes itself (404, 405, 408, and the others in the error table) has the same deadline as a handler's response |

Reads never wait: each connection is polled with I/O timeout 0. Timeouts are checked once per `Process()` call, so they are as exact as the call rate of the loop. `SetTimeouts()` affects later checks. The listener's accept timeout is set to 0 by the constructor.

A 408 for a request body needs `RespondLater`. A handler without it writes its response before the body arrives, so when the request timeout passes during the body, the server closes the connection and writes nothing more.

The response deadline bounds the writes of a handler's response. The deadline is set when the handler starts. A write with no time left fails with timeout, and the connection closes. So one client that does not read holds `Process()` for at most the response deadline, plus one send. Then the connection closes, and its slot is free for the next client. The server never waits longer than that for one client's handler response.

Other fixed sizes: a read takes at most 128 bytes per step, and a connection's request line and header line each hold `LineBytes` bytes.

## Error statuses

| Status | When | Response |
|--------|------|----------|
| 400 | Malformed request line or header, a missing `Host` on HTTP/1.1, folded headers, bad or conflicting `Content-Length`, or a handler, or a run of a deferred step, with a failed `ReadParameter()` or `ReadQuery()` and no response started | Generated responses close the connection. A handler's 400 keeps the connection if the request is keep-alive. A deferred step's 400 runs `abandoned` first |
| 404 | No pattern matches the path | Closed after the response |
| 405 | The path matches, but no route has the method | `Allow` lists the methods of the matching patterns, in the order GET, HEAD, POST, PUT, DELETE, OPTIONS, with `, ` between them. A GET route also lists HEAD. Closed after the response |
| 408 | The request did not complete within the request timeout, and no response had started. A body of a request with a deferred answer counts too, and so does its upload limit | Closed after the response. `abandoned` runs when it has one |
| 414 | Request line longer than `LineBytes` | Closed after the response |
| 431 | Header line longer than `LineBytes`, or the captured values do not fit in `CaptureBytes` | Closed after the response |
| 500 | The handler returned with no response started and the bad-request flag not set, or the wait limit of `RespondLater` passed | Keeps the connection if the request is keep-alive |
| 501 | Method token other than the six above, or a `Transfer-Encoding` request header | Closed after the response |
| 505 | HTTP version other than HTTP/1.0 or HTTP/1.1 | Closed after the response |

Generated responses (404, 405, 408, 414, 431, 501, 505, and parser 400) have no body and send `Connection: close`.

## HEAD

- A HEAD request takes the HEAD route of the path, or the GET route when there is none. The handler runs with `Method()` equal to `Head`.
- The writer suppresses the body: `WriteBody` accepts the bytes and writes nothing, and the headers still carry the length given to `StartBody`.

## Limits

- No percent-decoding. Path parameters and query values are the raw bytes of the target.
- No pipelined takeover: `TakeOver()` refuses a request that has bytes after its head, or a body.
- No heap. Every slot, parser, buffer and exchange is part of the `HttpServer` object.
- `Process()` never waits for input. A handler that blocks stalls every connection until it returns.
- `Process()` reads at most 128 bytes of each connection and takes one new connection. It returns true when it did something, and more may be left then. A loop that sleeps or waits between its calls does so only after a call that returned false: `if (!server.Process()) { seen = runner.WaitForActivity(seen, 100U); }`. Otherwise the rest of a longer request waits for the end of the sleep.
- Writes can wait during a response, each for at most the time left before the response deadline (2000 ms by default), because a write has no non-blocking form.
- A 408 closes the connection without reading the bytes still in the receive buffer. The client may then see a connection reset instead of the 408.
- The listener's pool must not hold more connections than `MaxConnections`.
- A pipelined request is handled only after the handler of the request before it has returned. With `RespondLater`, it is handled only when the step's first run answers; otherwise its bytes are dropped and the connection closes after the response (see Answer later).

## WebSocket route

A WebSocket endpoint is one route of this server: `WebSocketUpgrade<Server>` with `KeepWebSocketHandshakeHeaders()`, and the sessions are addressed by id in the same loop. See [WebSocketServer](../WebSocket/WebSocketServer.md#route-and-sessions).

## Memory cost

`sizeof(HttpServer<...>)` is the whole cost of the server object, and it is the number to budget. It is the sum of the connection slots below. The route table is compile-time data and adds no per-connection memory.

| Template parameter | Cost | Notes |
|--------------------|------|-------|
| `MaxConnections` | One connection slot per unit (a `uint8`, so at most 255) | Each slot holds one parser, one optional `HttpExchange`, and the state of one connection |
| `LineBytes` | Two buffers of `LineBytes + 1` bytes per slot | The line buffer and the copy of the request target |
| `CaptureBytes` | `CaptureBytes` bytes per slot | Captured header values; each stored value also takes 8 bytes of bookkeeping |
| Route set | None per slot | The routes, the kept headers and the trie are constants; a builder holds at most 32 routes |
| `WriteBufferBytes` | `WriteBufferBytes` bytes once per server, and 16 bytes per slot for the buffer span and the gathered count of the slot's exchange | 0 writes each part at once. The 16 bytes per slot stay with 0, because the exchange holds them whatever the size |

Each `Process()` call also uses a 128-byte read buffer on the stack.

The probe below includes the deferred answer: the step, the abandoned callback and the wait limit in each slot's `HttpExchange`, and the wait state and the first-byte tick of each connection, which the upload limit uses. The server holds the upload limit once. The growth is paid whether or not a handler uses `RespondLater`.

### Measured size

The probes in `Common/Protocols/Network/Http/.test/size/` build one server with one GET route, and one with a GET route and a WebSocket route, at `-Os`. The sizes are in bytes of the object file, measured with ARM GCC 15.2.1.

| Build | text | data | bss |
|-------|------|------|-----|
| Cortex-M4, one GET route, `WriteBufferBytes` 256 (default) | 6853 | 4 | 1640 |
| Cortex-M4, one GET route, `WriteBufferBytes` 0 | 6821 | 4 | 1384 |
| Cortex-M4, GET and WebSocket routes, `WriteBufferBytes` 256 | 12466 | 4 | 2832 |
| Cortex-M4, GET and WebSocket routes, `WriteBufferBytes` 0 | 12432 | 4 | 2576 |
| Cortex-M0+, one GET route, `WriteBufferBytes` 256 | 7003 | 4 | 1640 |
| Cortex-M0+, one GET route, `WriteBufferBytes` 0 | 6987 | 4 | 1384 |
| Cortex-M0+, GET and WebSocket routes, `WriteBufferBytes` 256 | 12786 | 4 | 2832 |
| Cortex-M0+, GET and WebSocket routes, `WriteBufferBytes` 0 | 12768 | 4 | 2576 |

The probes build two connection slots (`MaxConnections` 2). The WebSocket rows are the server with a WebSocket route, which adds the session pool and the upgrade of [WebSocketServer](../WebSocket/WebSocketServer.md). Their link keeps no `__throw_*` helper (the probe's `FORBID abort "__throw_*"`).

`text` is the code, and it includes the read-only data. `bss` is the RAM of the server object, and it includes the write buffer of `WriteBufferBytes`. It does not count the buffers that the caller places.

Choose `CaptureBytes` for the largest total of the kept headers of one request, and `LineBytes` for the longest request target the device must accept. Longer requests are answered 414 or 431.
