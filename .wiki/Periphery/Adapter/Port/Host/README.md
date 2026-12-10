# Host socket port

**Host only.** This port is the PC's own sockets, so the host tests can run the network code on the PC: a client against a server, a server against curl or a browser. It is never built for a target. Its headers say so, and the ESP32 build does not include them.

Folder: `Periphery/Adapter/Port/Host/`

| Class | Implements | Header |
|-------|------------|--------|
| `SocketAdapterHost` | [SocketAdapter](../../SocketAdapter.md), TCP client | `SocketAdapterHost.h` |
| `SocketListenerAdapterHost<MaxConnections>` | [SocketListenerAdapter](../../SocketListenerAdapter.md) | `SocketListenerAdapterHost.h` |
| `DatagramAdapterHost` | [DatagramAdapter](../../DatagramAdapter.md) | `DatagramAdapterHost.h` |

`SocketHostPlatform.h` is private to the three headers. It holds every difference between the two socket APIs, so the three read the same on both:

- **Windows (MinGW or MSVC):** Winsock2. `WSAStartup` runs once, on the first socket call. Link `ws2_32`; the test CMake files do this with `LIBS "$<$<PLATFORM_ID:Windows>:ws2_32>"`.
- **Other hosts (Linux in CI):** POSIX sockets.

## What differs from the ESP32 port

- `SocketAdapterHost` is TCP only. `Tls` and `Udp` return `notSupported`, so a test never runs over plain TCP by mistake. Unconnected UDP is `DatagramAdapterHost`.
- Reads wait with `select()`, not with `SO_RCVTIMEO`, so a zero I/O timeout is a poll on both systems. Writes use `SO_SNDTIMEO`, which Winsock takes in milliseconds and POSIX in a `timeval`.
- `Open()` connects without blocking, so the connect timeout holds on Windows too.
- Datagram truncation: POSIX reads the full length with `MSG_TRUNC`. Winsock fails with `WSAEMSGSIZE` after filling the buffer, and the port reports that as `truncated`.
- `SO_REUSEADDR` is set on POSIX only. On Windows it would let a second socket take a port that is in use.
- The multicast join is `IP_ADD_MEMBERSHIP` on both. Whether datagrams arrive depends on the network, so the tests check only the join's result.

## Test-only hook

`SocketAdapterHost::beforeRead` runs before every `ReadByteArray()`. The HTTP integration test uses it to defragment a heap between reads. It is not part of the contract.

## Users

| Test | Label | Uses |
|------|-------|------|
| `Common/Protocols/Network/Http/.test/TestHttpIntegration.cpp` | `Http` | `SocketAdapterHost` against `http_server.py` |
| `Common/Protocols/Network/WebSocket/.test/TestLive.cpp` | `WebSocket` | `SocketAdapterHost` against `ws_server.py` |
| `Periphery/Adapter/SocketListener/.test` | `SocketListener` | the listener and the client socket on 127.0.0.1 |
| `Periphery/Adapter/Datagram/.test` | `Datagram` | the datagram socket on 127.0.0.1 |

The servers that later steps add (HTTP, WebSocket, SSE, mDNS, captive-portal DNS) run as PC programs on this port, so they can be tested with curl, a browser and WebSocket clients.

## Example

A PC program that accepts one connection on a free port and echoes one line:

```cpp
#include <Adapter/Port/Host/SocketListenerAdapterHost.h>
#include <cstdio>


int main() {
    SocketListenerAdapterHost<4> listener;
    SocketListenerAdapter::Parameters parameters;
    parameters.port = 8080;
    if (listener.SetParameters(parameters) != ResultStatus::ok) {
        return 1;
    }

    listener.SetAcceptTimeout(5000);
    Result<SocketAdapter *> accepted = listener.Accept();
    if (accepted.IsErr()) {
        return 1;
    }

    uint8 line[128];
    Result<uint32> received = accepted.Value()->ReadByteArray(line, sizeof(line));
    if (received.IsOk()) {
        accepted.Value()->WriteByteArray(line, received.Value());
    }

    accepted.Value()->Close();
    listener.Deinitialization();
    return 0;
}
```
