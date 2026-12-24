# SocketListenerAdapter

Abstract adapter for a TCP listening socket. It binds a port, listens, and hands out the connections that clients open. Each connection is a [SocketAdapter](SocketAdapter.md), taken from a pool that the listener owns, so accepting needs no heap.

The link must be up before `SetParameters()`, which binds the port. The adapter does not bring the link up, as with [SocketAdapter](SocketAdapter.md).

Header: `#include <Adapter/SocketListenerAdapter.h>`

The class is not a template, for the same reason as `SocketAdapter`: an external module with its own TCP/IP stack implements the same interface. The ports add the pool size as a template argument:

| Port | Class | Header |
|------|-------|--------|
| ESP32 | `SocketListenerAdapterESP<MaxConnections>` | `Adapter/Port/ESP32/Common/SocketListenerAdapterESP.h` |
| Host (tests only) | `SocketListenerAdapterHost<MaxConnections>` | `Adapter/Port/Host/SocketListenerAdapterHost.h`, see [Host port](Port/Host/Readme.md) |
| TCP/IP stack of VHAL | `SocketListenerPort<Runner, PoolSize>` | `Protocols/Network/TcpIp/SocketListenerPort.h`, see [SocketPorts](../../Common/Protocols/Network/TcpIp/SocketPorts.md) |

## Parameters

```cpp
struct Parameters {
    uint16 port = 0;
    uint8 backlog = 2;
};
```

| Field | Default | Description |
|-------|---------|-------------|
| `port` | `0` | Port to bind. `0` asks the stack for a free port; `GetLocalPort()` reports which one it chose |
| `backlog` | `2` | Connections the stack may queue while none is accepted yet |

## API

| Method | Return | Description | Errors |
|--------|--------|-------------|--------|
| `SetParameters(Parameters val)` | `ResultStatus` | Closes the listener and every pooled connection, then binds and listens with `val` | `ok`, `noInit` (stack not started, ESP32), `noConnection` (bind or listen failed), or the status of the `beforePeripheryInitialization` hook |
| `GetParameters()` | `const Parameters&` | Current parameters | None |
| `SetAcceptTimeout(uint32 val)` | `void` | Limit for one `Accept()` in milliseconds, default `10000`. `0` makes `Accept()` non-blocking | None |
| `Accept()` | `Result<SocketAdapter*>` | Returns an open connection from the pool, or an error. See [Pool](#pool) | `noInit`, `noConnection`, `busy`, `timeout`, `readError` |
| `GetLocalPort()` | `Result<uint16>` | The port the listener is bound to. Useful after `SetParameters()` with `port` `0` | `noInit`, `noConnection` |
| `Close()` | `ResultStatus` | Stops listening. Connections already accepted stay open | `ok` |
| `Deinitialization()` | `ResultStatus` | Closes the listener and every pooled connection. Afterwards the operations return `noInit` until the next `SetParameters()` | `ok`, or the status of the `beforePeripheryDeinitialization` hook |

`Accept()` return values:

| Status | When |
|--------|------|
| `noInit` | The adapter is deinitialized |
| `noConnection` | The listener is closed (after `Close()`, or never set up) |
| `busy` | Every pool slot is in use. Nothing is accepted; the pending connection stays queued |
| `timeout` | No connection is pending within the accept timeout |
| `readError` | The wait for a connection failed |

## Pool

The listener holds `MaxConnections` connections. `Accept()` takes a free slot and returns it as a `SocketAdapter*`:

- A slot is in use while its connection is open. The caller frees it with `Close()` on that connection.
- With every slot in use, `Accept()` returns `busy` without taking the pending connection. The connection waits in the stack's queue (`backlog`) until a slot is free, and the next `Accept()` takes it.
- The pointer refers to a slot for the life of the listener. After the caller closes the connection, the slot can be reused for another connection, so the old pointer then refers to the new one.
- The returned connection behaves like a client `SocketAdapter`: `ReadByteArray()`, `WriteByteArray()`, `SetIoTimeout()`, `GetPeer()` and `Close()` work as described on [SocketAdapter](SocketAdapter.md). Its `Open()` returns `invalidParameter`, because it is already connected.

`MaxConnections` must be at least `1`; a smaller value does not compile.

## Timeouts

`SetAcceptTimeout()` limits one `Accept()`. With `0`, `Accept()` only polls: it returns `timeout` at once when nothing is pending. The limit does not apply to the connections: each one has its own I/O timeout, set with `SetIoTimeout()` on that connection. A connection starts with the default `10000` (`SocketAdapter::DefaultIoTimeoutMs`) and with the default `SocketAdapter::Parameters`, also when its slot was used before.

`busy` returns at once, without waiting. A loop that calls `Accept()` while every slot is in use spins, so the loop should wait a short time after `busy`.

## Deinitialization

`Deinitialization()` closes the listener and every pooled connection. The clients see the connections end, and the connection objects refuse with `noInit`. The IP stack and the link are not stopped. Call it from the task that runs `Accept()`, as with `SocketAdapter`.

The destructor calls `Deinitialization()` for an initialized listener and `Close()` for one that was never set up.

## Example: accept loop

An accept loop that answers one request per connection. It runs in one task and returns when the listener is deinitialized or closed.

```cpp
#include <Adapter/SocketListenerAdapter.h>
#include <System/System.h>


// Answers each connection with a fixed response, then closes it so its slot is free for the next client.
void ServeHttp(SocketListenerAdapter& listener) {
    listener.SetAcceptTimeout(1000);

    while (true) {
        Result<SocketAdapter *> accepted = listener.Accept();
        if (accepted.IsErr()) {
            switch (accepted.Error()) {
                case ResultStatus::timeout:
                    continue;
                case ResultStatus::busy:
                    // Every slot is in use. Wait so the loop does not spin while a client finishes.
                    System::DelayMs(10);
                    continue;
                default:
                    // noInit or noConnection: the listener is deinitialized or closed.
                    return;
            }
        }

        SocketAdapter *connection = accepted.Value();
        connection->SetIoTimeout(2000);

        uint8 request[256];
        Result<uint32> received = connection->ReadByteArray(request, sizeof(request));
        if (received.IsOk()) {
            connection->WriteString("HTTP/1.0 200 OK\r\nContent-Length: 2\r\n\r\nOK");
        }

        connection->Close();
    }
}
```

The first `ReadByteArray()` may return fewer bytes than the request. The example reads once for brevity; a real server reads until it has the whole request.

## ESP32 Port

`SocketListenerAdapterESP<MaxConnections>` (`Periphery/Adapter/Port/ESP32/Common/SocketListenerAdapterESP.h`) is built on the lwIP sockets, the same as [SocketAdapterESP](SocketAdapter.md#esp32-port). It needs the same ESP-IDF components (`REQUIRES lwip esp_netif esp-tls mbedtls`) and the TCP/IP stack started by the Wi-Fi adapter. Until then `SetParameters()` returns `noInit` and calls no lwIP function.

- `Accept()` waits for a pending connection with `lwip_select()`, for at most the accept timeout, then takes it with `lwip_accept()`, which does not wait.
- The listener socket is non-blocking. An accepted connection is switched to blocking, because lwIP can pass the non-blocking flag on.
- `SetParameters()` uses `SO_REUSEADDR`, so a port that was just closed can be bound again.
