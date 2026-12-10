# DatagramAdapter

Abstract adapter for a UDP socket that is not connected to one peer. It binds a local port, sends to any endpoint, and receives from any sender. This is what a discovery or a multicast service needs, for example mDNS on `224.0.0.251:5353`.

[SocketAdapter](SocketAdapter.md) with `Protocol::Udp` is different: it fixes one peer in `Open()`, and it cannot receive from anyone else.

The link must be up before `SetParameters()`, which binds the port. The adapter does not bring the link up.

Header: `#include <Adapter/DatagramAdapter.h>`

The class is not a template, for the same reason as `SocketAdapter`. The ESP32 port is `DatagramAdapterESP` (`Periphery/Adapter/Port/ESP32/Common/DatagramAdapterESP.h`). The host port for the tests is `DatagramAdapterHost`, see [Host port](Port/Host/README.md).

## Parameters

```cpp
struct Parameters {
    uint16 localPort = 0;
    bool broadcast = false;
};
```

| Field | Default | Description |
|-------|---------|-------------|
| `localPort` | `0` | Local port to bind. `0` asks the stack for a free port; `GetLocalPort()` reports which one it chose |
| `broadcast` | `false` | Allows `SendTo()` to a broadcast address |

## Datagram

```cpp
struct Datagram {
    uint32 size = 0;
    Endpoint from;
    bool truncated = false;
};
```

| Field | Description |
|-------|-------------|
| `size` | Bytes copied into the buffer. When `truncated` is set, this is the buffer size, not the datagram size |
| `from` | Address and port of the sender. `Endpoint` is defined in `Adapter/Utilities/NetworkTypes.h` |
| `truncated` | The datagram was larger than the buffer. The rest is dropped, as UDP does |

## API

| Method | Return | Description | Errors |
|--------|--------|-------------|--------|
| `SetParameters(Parameters val)` | `ResultStatus` | Closes the socket, then binds `val.localPort` | `ok`, `noInit` (stack not started, ESP32), `noConnection` (bind failed), or the status of the `beforePeripheryInitialization` hook |
| `GetParameters()` | `const Parameters&` | Current parameters | None |
| `SetIoTimeout(uint32 val)` | `void` | Limit for one `ReceiveFrom()` in milliseconds, default `10000`. `0` makes `ReceiveFrom()` non-blocking, as for `SocketAdapter` | None |
| `SendTo(const Endpoint& to, std::span<const uint8> data)` | `ResultStatus` | Sends one datagram whole, or returns an error | `noInit`, `noConnection`, `writeError` |
| `ReceiveFrom(std::span<uint8> buffer)` | `Result<Datagram>` | Receives one datagram into `buffer` | `noInit`, `noConnection`, `invalidParameter` (empty buffer), `timeout`, `readError` |
| `JoinMulticast(Ipv4Address group)` | `ResultStatus` | Joins a multicast group, such as `224.0.0.251` | `ok`, `noInit`, `noConnection` (the stack refused), `invalidParameter` (not a multicast address) |
| `LeaveMulticast(Ipv4Address group)` | `ResultStatus` | Leaves a group joined with `JoinMulticast()` | As `JoinMulticast()` |
| `GetLocalPort()` | `Result<uint16>` | The port the socket is bound to | `noInit`, `noConnection` |
| `Close()` | `ResultStatus` | Closes the socket. Until the next `SetParameters()`, `SendTo()` and `ReceiveFrom()` return `noConnection` | `ok` |
| `Deinitialization()` | `ResultStatus` | Closes the socket and marks the adapter deinitialized. Afterwards the operations return `noInit` until the next `SetParameters()` | `ok`, or the status of the `beforePeripheryDeinitialization` hook |

## Timeouts

`ReceiveFrom()` uses the I/O timeout as `SocketAdapter::Read()` does. It returns `timeout` when no datagram arrives within the limit. With `SetIoTimeout(0)` it returns `timeout` at once when nothing is queued.

## Truncation

A datagram larger than the buffer is not an error. `ReceiveFrom()` copies the buffer's worth, sets `truncated`, and drops the rest. The caller decides whether a cut datagram is useful; an answer to a request usually is not.

## Multicast

`JoinMulticast()` asks the stack to deliver a group's datagrams to this socket. Whether any arrive depends on the network: on a link without multicast, a join can succeed and nothing is received. A join that the stack refuses returns `noConnection`.

Each socket keeps its own memberships. `LeaveMulticast()` ends one; `Close()` or `Deinitialization()` ends the socket's memberships with it.

## Example: UDP echo

Answers each datagram with the same bytes, to whoever sent it. It runs in one task and returns when the adapter is deinitialized or closed.

```cpp
#include <Adapter/DatagramAdapter.h>
#include <span>


void UdpEcho(DatagramAdapter& socket) {
    socket.SetIoTimeout(1000);

    uint8 buffer[512];
    while (true) {
        Result<DatagramAdapter::Datagram> received = socket.ReceiveFrom(std::span<uint8>(buffer, sizeof(buffer)));
        if (received.IsErr()) {
            if (received.Error() == ResultStatus::timeout) {
                continue;
            }

            return;
        }

        // A cut datagram is not echoed: the reply would differ from what was sent.
        if (received.Value().truncated) {
            continue;
        }

        socket.SendTo(received.Value().from, std::span<const uint8>(buffer, received.Value().size));
    }
}
```

## Example: listen on a multicast group

```cpp
#include <Adapter/DatagramAdapter.h>

// mDNS. The socket binds the mDNS port and joins its group. A PC may already hold port 5353 for its own mDNS service, so
// binding can fail there.
ResultStatus ListenMdns(DatagramAdapter& socket) {
    DatagramAdapter::Parameters parameters;
    parameters.localPort = 5353;

    ResultStatus status = socket.SetParameters(parameters);
    if (status != ResultStatus::ok) {
        return status;
    }

    return socket.JoinMulticast(Ipv4Address(224, 0, 0, 251));
}
```

## ESP32 Port

`DatagramAdapterESP` (`Periphery/Adapter/Port/ESP32/Common/DatagramAdapterESP.h`) uses `lwip_socket(AF_INET, SOCK_DGRAM)`, `lwip_sendto()`, `lwip_recvmsg()` and `IP_ADD_MEMBERSHIP`. It needs the same ESP-IDF components as [SocketAdapter](SocketAdapter.md#esp32-port) and the started TCP/IP stack.

`ReceiveFrom()` uses `lwip_recvmsg()` rather than `lwip_recvfrom()`: `lwip_recvfrom()` returns the copied length and gives no sign that a datagram was cut short, while `lwip_recvmsg()` returns the full length and sets `MSG_TRUNC`.
