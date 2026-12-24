# SocketAdapter

Abstract adapter for one client connection: TCP, UDP or TLS over TCP. The adapter carries the data and does not know which link is underneath. The same code that uses a `SocketAdapter&` runs over Wi-Fi, Ethernet or a modem, as long as the link is up.

The link and the data are separate. [WiFiAdapter](WiFiAdapter.md) controls the link: it scans, joins and runs an access point. `SocketAdapter` only opens, reads and writes one connection. The link must be up before `Open()` is called. The adapter does not bring it up.

One adapter holds one connection. Call `Open()` again to connect to another peer.

Header: `#include <Adapter/SocketAdapter.h>`

The class is not a template, for the same reason as `WiFiAdapter`: an external module with its own TCP/IP stack implements the same interface.

The TCP/IP stack of VHAL is such a module. Its `SocketPort` is the adapter of one client connection, built over the stack's runner (see [SocketPorts](../../Common/Protocols/Network/TcpIp/SocketPorts.md)). The ports of this page are the ESP32 port below, and the PC port `SocketAdapterHost`, which the tests use.

## Enums

| Enum | Values | Description |
|------|--------|-------------|
| `Protocol` | `Tcp`, `Udp`, `Tls` | Transport. `Tls` is TLS over TCP |

## Parameters

```cpp
struct Parameters {
    Protocol protocol = Protocol::Tcp;
    const char *caCertificate = nullptr;
    uint32 connectTimeoutMs = 10000;
};
```

| Field | Default | Description |
|-------|---------|-------------|
| `protocol` | `Tcp` | Transport used by `Open()` |
| `caCertificate` | `nullptr` | `Tls` only. PEM text of the CA certificate that signs the server. It must stay valid until `Open()` returns. `nullptr` verifies the server against the certificate set built into the port |
| `connectTimeoutMs` | `10000` | Limit for `Open()` in milliseconds: the TCP connect and, for `Tls`, the TLS handshake. Must be above `0`; `0` makes `Open()` return `invalidParameter`. It does not limit `Read()` or `Write()` |

## API

| Method | Return | Description | Errors |
|--------|--------|-------------|--------|
| `SetParameters(Parameters val)` | `ResultStatus` | Apply protocol, CA certificate and connect timeout. Closes the current connection | `ok`, or the status of the `beforePeripheryInitialization` hook on the ESP32 port |
| `GetParameters()` | `const Parameters&` | Current parameters | None |
| `SetIoTimeout(uint32 val)` | `void` | Limit for one `Read()` and one `Write()`, in milliseconds (default `10000`). Applied at once to an open connection, so it can change between reads. Before the first `Open()` the value is applied by `Open()`. `0` makes `Read()` non-blocking (see [I/O timeout 0](#io-timeout-0)) | None |
| `GetIoTimeout()` | `uint32` | The I/O limit that `SetIoTimeout()` last set, in milliseconds. A new connection has `SocketAdapter::DefaultIoTimeoutMs` (`10000`), also a connection that a listener hands out again | None |
| `SetTimeout(uint32 val)` | `void` | Sets `Parameters::connectTimeoutMs` and the I/O timeout to `val`. This is the single timeout of earlier versions: existing code keeps its behaviour. Use `SetIoTimeout()` to change only the I/O limit | None |
| `Open(const char *host, uint16 port)` | `ResultStatus` | Connect to `host` and `port`. `host` is a name or a dotted IPv4 address. For `Udp`, it fixes the peer for `Write()` and `Read()`. Closes any open connection first | `noInit`, `invalidParameter`, `notFound`, `noConnection`, `timeout`, `notSupported`, `outOfMemory` |
| `Close()` | `ResultStatus` | Close the connection. Safe to call when nothing is open | `ok` |
| `IsOpen()` | `bool` | `true` while a connection exists | None |
| `Resolve(const char *host)` | `Result<Ipv4Address>` | Look up the IPv4 address of `host` | `noInit`, `invalidParameter`, `notFound` |
| `GetPeer()` | `Result<Endpoint>` | Address and port of the other end of the open connection: the server of a client connection, or the client of a connection that a [SocketListenerAdapter](SocketListenerAdapter.md) accepted. `Endpoint` is `{ Ipv4Address address; uint16 port; }` from `Adapter/Utilities/NetworkTypes.h`. A port that cannot report it returns `notSupported` (the default in the base class, for external stacks) | `noInit`, `noConnection`, `notSupported` |
| `WriteByteArray(const uint8 *buffer, uint32 size)` | `ResultStatus` | Send the whole buffer or return an error | `noInit`, `timeout`, `writeError` |
| `ReadByteArray(uint8 *buffer, uint32 size)` | `Result<uint32>` | Receive 1 to `size` bytes. Value: bytes received | `noInit`, `invalidParameter`, `timeout`, `connectionClosed`, `readError` |
| `Write<DataType>(const DataType& data)` | `ResultStatus` | Send the bytes of one object | As `WriteByteArray()` |
| `WriteArray<DataType>(const DataType *buffer, uint32 size)` | `ResultStatus` | Send `size` objects | As `WriteByteArray()` |
| `WriteString(const char *string)` | `ResultStatus` | Send a null-terminated string, without the terminator | As `WriteByteArray()` |
| `ReadExact(uint8 *buffer, uint32 size)` | `ResultStatus` | Read until `size` bytes are filled. Returns the first error from `ReadByteArray()` | As `ReadByteArray()` |

`Read()` returns `timeout` when nothing arrives within the timeout. It returns `connectionClosed` when the peer closes the connection. A timeout does not close the connection, so `Read()` can be called again.

`ReadExact()` may have consumed part of the buffer before it returns an error.

### I/O timeout 0

`SetIoTimeout(0)` makes `Read()` a poll: it returns `timeout` at once when no byte is buffered, and it never waits. A
read that does find data returns it at once as well. This is what a client needs to read results between paced writes.

`Write()` cannot poll, because a buffer that is only partly sent cannot be resumed. With `0`, `Write()` waits up to
`Parameters::connectTimeoutMs` instead.

A partly received TLS record is kept across a `timeout`: the next `Read()` continues it. The `timeout` status is not an
error and does not close the connection.

## ESP32 Port

`ASocket` is `SocketAdapterESP` (`Periphery/Adapter/Port/ESP32/Common/SocketAdapterESP.h`), built on the ESP-IDF lwIP sockets and `esp-tls`. Enabled by `#define VHAL_ESP32_SOCKET`.

Header: `#include <Adapter/Port/ESP32/Common/SocketAdapterESP.h>`

### Constructor

```cpp
SocketAdapterESP();
```

The copy constructor and copy assignment are deleted. The destructor closes the connection.

### Start Order

The ESP-IDF TCP/IP stack is started by the Wi-Fi adapter. Its `SetParameters()` initializes the driver and starts the stack (see [WiFiAdapter: SetParameters](WiFiAdapter.md#setparameters)). Call the Wi-Fi adapter's `SetParameters()` before any socket call. Connecting the link is a separate step and is not needed for the stack to start.

Until the stack is started, `Open()` and `Resolve()` return `noInit` and do not call lwIP. The adapter does not start the stack itself: ESP-IDF expects `esp_netif_init()` to be called once at application start, so starting it from a socket call would break that rule.

| Call without a started stack | Result |
|------------------------------|--------|
| `Open()` | `noInit` |
| `Resolve()` | `noInit` |

`Connect()` on the Wi-Fi adapter also returns `noInit` when `SetParameters()` was not called, and it does not start the stack.

### SetParameters

`SetParameters()` runs `beforePeripheryInitialization` (if set), closes any open connection, then runs `afterPeripheryInitialization` (if set). A non-`ok` result from the first hook is returned and nothing is closed.

### ESP-IDF Components

Add these to `REQUIRES` in the component `CMakeLists.txt`. `esp_netif` is there because the port's platform header includes `esp_netif.h`:

```cmake
REQUIRES lwip esp_netif esp-tls mbedtls
```

### Behaviour

- Every connection is blocking. `SO_RCVTIMEO` is the I/O timeout, so one `Read()` waits at most that long. `SO_SNDTIMEO` is the I/O timeout as well, or the connect timeout when the I/O timeout is `0`. `SetIoTimeout()` applies the new values to an open connection at once.
- I/O timeout `0`: `SO_RCVTIMEO` cannot express it, because lwIP waits forever for a zero value. `Read()` therefore sets `O_NONBLOCK` on the socket for that one call (TLS) or passes `MSG_DONTWAIT` (TCP), and returns `timeout` when nothing is buffered.
- `Open()` limits the TCP connect and, for `Tls`, the TLS handshake with `connectTimeoutMs` (`esp_tls_cfg_t::timeout_ms`). The I/O timeout does not apply to the handshake.
- The adapter uses the `lwip_*` names on purpose, because the POSIX names may be redefined as macros by the lwIP configuration.
- Only IPv4 is used: name lookup is `AF_INET`.
- `Open()` connects with a non-blocking connect limited by `connectTimeoutMs`, for `Tcp` and `Udp`. `Udp` sets the peer with `connect()` and sends and receives on that socket.
- A name lookup is not limited by the timeout. `Open()` with a name and `Resolve()` wait for the lwIP DNS client, which retries on its own timers: a few seconds with the lwIP defaults, longer if the DNS server is slow. A dotted IPv4 address is parsed without a DNS query.
- Without an IP address (link up but DHCP not finished, or no link), no DNS server is set. A name lookup then returns `notFound` at once. `Open()` with a dotted IPv4 address fails with `noConnection` when there is no route to the peer.
- `Read()` and `Write()` on `Tls` use the TLS connection. A `Write()` that times out on TLS is returned as `timeout` and is not retried, because the TLS state is then unknown.
- `Close()` is always `ok`.
- `GetPeer()` calls `lwip_getpeername()` on the socket under the connection, TLS included.

### TLS Verification

`Tls` always verifies the server. `Parameters` has no option to skip verification, and the port does not disable it.

| `caCertificate` | Certificate used | Result when not available |
|-----------------|------------------|---------------------------|
| PEM text | The given CA certificate | Not applicable |
| `nullptr` | The built-in certificate bundle (`CONFIG_MBEDTLS_CERTIFICATE_BUNDLE`) | `Open()` returns `notSupported` when the bundle is not enabled in `sdkconfig` |

A failed handshake, including a failed verification, is returned as `noConnection` from `Open()`. The port does not report the cause separately.

### Return Values

| Method | Status | When |
|--------|--------|------|
| `Open()` | `noInit` | TCP/IP stack not started. See [Start Order](#start-order) |
| | `invalidParameter` | `host` is `nullptr` or empty, or `connectTimeoutMs` is `0` |
| | `notFound` | Name lookup failed (`Tcp` and `Udp`) |
| | `noConnection` | Socket could not be created, `Tcp` connect refused or failed, socket timeout could not be set, or TLS handshake failed (including verification) |
| | `timeout` | `Tcp` connect did not complete within `connectTimeoutMs` |
| | `notSupported` | `Tls` with `caCertificate` `nullptr` and no certificate bundle |
| | `outOfMemory` | `Tls` could not allocate the TLS connection |
| `Resolve()` | `noInit` | TCP/IP stack not started. See [Start Order](#start-order) |
| | `invalidParameter` | `host` is `nullptr` or empty |
| | `notFound` | Lookup failed or returned no IPv4 address |
| `Read()` | `noInit` | No connection open |
| | `invalidParameter` | `size` is `0` |
| | `connectionClosed` | Peer closed the connection |
| | `timeout` | No data within the timeout (`EAGAIN`, or TLS wants read or write) |
| | `readError` | Any other error |
| `Write()` | `noInit` | No connection open |
| | `timeout` | Nothing could be sent within the timeout (`EAGAIN`, or TLS wants read or write) |
| | `writeError` | Any other error, or nothing was accepted |

## Deinitialization on ESP32

`Deinitialization()` closes the connection. For TCP and UDP that is the lwIP socket (`Close()`, which calls `lwip_close()`). For TLS it is the esp-tls connection: `esp_tls_conn_destroy()` in `components/esp-tls/esp_tls.c` closes the socket under it and frees the connection. The state then becomes deinitialized. `Open()`, `Resolve()`, `WriteByteArray()` and `ReadByteArray()` return `noInit` until the next `SetParameters()`. `Close()` still returns `ok` and does nothing once the connection is closed. A failing before-hook changes nothing. The destructor calls `Deinitialization()` for an initialized adapter and only `Close()` for one that was never set up.

Call `Deinitialization()` from the task that uses the socket. A `Read()` or a `Write()` on another task has no lock, and it may still be inside lwIP when the socket closes.

What is left running: the lwIP TCP/IP stack, the network interface, DNS and the link under it (Wi-Fi, Ethernet). The adapter does not create any of them, so it does not stop them.

## BSP Configuration Example

```cpp
// Bsp.h
class Bsp {
public:
    static ASocket httpClient;
};

// Bsp.cpp
ASocket Bsp::httpClient;
```

The member is not named `socket`: the port header notes that the POSIX names may be redefined as macros by the lwIP configuration.

## Usage Example

A function that works on any `SocketAdapter&`. It sends an HTTP/1.0 GET and copies the reply into `reply`. The server closes the connection at the end of an HTTP/1.0 reply, which is reported as `connectionClosed`. That is the normal end of the reply, not an error.

```cpp
#include <Adapter/SocketAdapter.h>
#include <cstdio>


// Returns ok when the reply was read to its end. received is the number of bytes copied.
ResultStatus HttpGet(SocketAdapter& client, uint16 port, const char *host, const char *path,
                     uint8 *reply, uint32 replySize, uint32& received) {
    received = 0;

    ResultStatus status = client.Open(host, port);
    if (status != ResultStatus::ok) {
        return status;
    }

    char request[256];
    snprintf(request, sizeof(request), "GET %s HTTP/1.0\r\nHost: %s\r\n\r\n", path, host);

    status = client.WriteString(request);
    if (status != ResultStatus::ok) {
        client.Close();
        return status;
    }

    while (received < replySize) {
        Result<uint32> result = client.ReadByteArray(reply + received, replySize - received);
        if (result.IsErr()) {
            client.Close();
            return (result.Error() == ResultStatus::connectionClosed) ? ResultStatus::ok : result.Error();
        }
        received += result.Value();
    }

    client.Close();
    return ResultStatus::ok;
}
```

Plain HTTP over the Wi-Fi station, with the link already `Ready`:

```cpp
uint8 reply[1024];
uint32 received = 0;

ResultStatus status = HttpGet(Bsp::httpClient, 80, "example.com", "/", reply, sizeof(reply), received);
```

TLS, with a CA certificate given in PEM text. Only the set-up differs: the function is the same.

```cpp
static const char caPem[] =
    "-----BEGIN CERTIFICATE-----\n"
    "...\n"
    "-----END CERTIFICATE-----\n";

Bsp::httpClient.SetParameters({
    .protocol = ASocket::Protocol::Tls,
    .caCertificate = caPem
});

uint8 reply[1024];
uint32 received = 0;

ResultStatus status = HttpGet(Bsp::httpClient, 443, "example.com", "/", reply, sizeof(reply), received);
if (status == ResultStatus::noConnection) {
    // Connection or handshake failed, including a certificate that does not verify
}
```

The `caPem` array is static, so it stays valid until `Open()` returns, as required by `caCertificate`.
