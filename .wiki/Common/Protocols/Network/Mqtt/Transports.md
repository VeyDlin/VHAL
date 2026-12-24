# Transports

The byte streams that the MQTT client and broker run on, and the two socket wrappers that ship with VHAL. A transport is a connection that the client opens. A listener hands out connections to the broker.

Header: `#include <Protocols/Network/Mqtt/Transport.h>`, with `Listener.h`, `SocketTransport.h` and `SocketListener.h` for the other contracts and wrappers.

## Table of Contents

- [Overview](#overview)
- [Connection and Transport](#connection-and-transport)
- [Listener](#listener)
- [SocketTransport](#sockettransport)
- [SocketListener](#socketlistener)
- [WebSocket](#websocket)
- [Example: A User's Transport](#example-a-users-transport)
- [Why There Are No Virtual Calls](#why-there-are-no-virtual-calls)
- [Tests](#tests)

## Overview

The MQTT code does not know what its byte stream is. It needs an ordered, lossless stream in both directions, and the contracts below name the few operations it uses. Any type that has those operations is a transport, with no base class to derive from.

The check is at compile time. A type that misses an operation, or returns another type from one, does not satisfy the concept, and the compiler error names the concept.

## Connection and Transport

`Mqtt::Connection<T>` is an open byte stream. Its members are:

| Member | Returns | Contract |
|--------|---------|----------|
| `Write(bytes, timeoutMs)` | `ResultStatus` | Sends all of `bytes` within `timeoutMs`, or returns an error. The error is `timeout` when the limit passes. A transport that cannot bound a write documents what `0` does. |
| `Read(buffer, timeoutMs)` | `Result<uint32>` | Receives 1 to `buffer.size()` bytes and returns their count. Returns `0` when nothing arrives within `timeoutMs`. A timeout of `0` never waits. A connection that the peer closed returns `noConnection`. |
| `Close()` | `ResultStatus` | Closes the connection. |
| `IsOpen() const` | `bool` | `true` while the connection is open. |

`Mqtt::Transport<T>` is a `Connection` that the client can open itself. It adds `Open(host, port)`, which connects to the server at `host` and `port` and returns `ResultStatus`. The broker does not call `Open()`. It gets open connections from a listener.

The return types are exact. A `Write()` that returns `bool` does not satisfy the concept, and neither does a `Read()` that returns a bare count instead of a `Result<uint32>`. `IsOpen()` must be callable on a const object, and every operation takes its timeout as a parameter.

The members are not virtual, so the type is used as a template argument. No base class is needed.

## Listener

`Mqtt::Listener<L>` is the source of the connections that the broker serves. It has one nested type and two members:

| Member | Contract |
|--------|----------|
| `ConnectionType` | The type of the connections that `Accept()` returns. It must satisfy `Connection`. |
| `Accept(timeoutMs)` | Returns `Result<ConnectionType>`. See the table below. |
| `Close()` | Stops listening. Returns `ResultStatus`. Connections that were already accepted stay open. |

The results of `Accept()`:

| Result | Meaning |
|--------|---------|
| `ok` | A connection, already open. The broker serves it, then calls its `Close()`. |
| `timeout` | No connection arrived within `timeoutMs`. A timeout of `0` never waits. |
| `busy` | Every connection slot is in use. The pending connection waits until a slot is free. |
| `noConnection` | The listener is closed. |
| any other error | Passed on to the caller as it is. |

The listener frees a slot. The broker calls `Close()` on each connection it is done with, and the listener is responsible for making that call free the slot. `SocketListener` does this by closing the pooled socket.

## SocketTransport

`Mqtt::SocketTransport<Adapter>` is a `Transport` over a `SocketAdapter`. The template argument defaults to `SocketAdapter`. The class holds a reference to the adapter and no other state. It does not own the adapter, so the adapter must outlive the transport. Over the TCP/IP stack of VHAL the adapter is a [SocketPort](../TcpIp/SocketPorts.md#socketport), and a broker's listener is a [SocketListenerPort](../TcpIp/SocketPorts.md#socketlistenerport).

The application sets the adapter's `Parameters` before `Open()`. This class does not read or change them:

| Parameter | Use |
|-----------|-----|
| `protocol` | `Tcp` for MQTT over TCP, `Tls` for MQTT over TLS over TCP. MQTT over UDP is not a transport here: it is a different protocol, MQTT-SN, and it is out of scope. |
| `caCertificate` | The PEM CA certificate that signs the broker, for `Tls`. It must stay valid until `Open()` returns. |
| `connectTimeoutMs` | The limit for the TCP connect and the TLS handshake. |

The members map onto the adapter as follows.

- `Open()`, `Close()` and `IsOpen()` call the adapter's own functions.
- `Write()` sets the adapter's I/O limit to its `timeoutMs`, then makes one write call. Empty bytes return `ok`. Bytes that are larger than the adapter's 32-bit size limit return `invalidParameter`, and nothing is cut short. A write with a timeout of `0` has no non-blocking form in the adapter, so it waits up to `Parameters::connectTimeoutMs`.
- `Read()` sets the adapter's I/O limit to its `timeoutMs`, then makes one read call of up to the size of the buffer. The adapter's results map onto the `Connection` contract this way:

| Adapter result | Transport result |
|----------------|------------------|
| `timeout` | `Ok(0)`: nothing arrived within the timeout |
| `connectionClosed` | `noConnection`: the peer closed the connection |
| any other error | returned as it is |

Each call sets the limit, so one operation costs one extra call into the adapter.

The application sets up TLS on the adapter and then opens the transport:

```cpp
#include <Adapter/SocketAdapter.h>
#include <Protocols/Network/Mqtt/SocketTransport.h>
#include <Utilities/Result/ResultStatus.h>

// Sets the adapter for TLS and a 5-second connect limit, then opens the connection to the broker.
ResultStatus OpenBrokerOverTls(SocketAdapter& adapter) {
	SocketAdapter::Parameters parameters;
	parameters.protocol = SocketAdapter::Protocol::Tls;
	parameters.connectTimeoutMs = 5000U;
	ResultStatus status = adapter.SetParameters(parameters);
	if (status != ResultStatus::ok) {
		return status;
	}

	Mqtt::SocketTransport<SocketAdapter> transport(adapter);
	return transport.Open("broker.example", 8883);
}
```

## SocketListener

`Mqtt::SocketListener<ListenerAdapter, Adapter>` is a `Listener` over a `SocketListenerAdapter`. It accepts TCP connections on the port that the adapter is bound to. The application binds the port before the broker runs, with `SocketListenerAdapter::SetParameters()`. The listener does not bind or listen itself.

The template arguments:

| Argument | Meaning |
|----------|---------|
| `ListenerAdapter` | The listener adapter that the application owns. The default is `SocketListenerAdapter`. A port can pass its own class instead. |
| `Adapter` | The type of the pooled connections. Each `Accept()` returns a `SocketTransport<Adapter>`. The default is `SocketAdapter`. |

The header has two `static_assert`s: `ListenerAdapter` must derive from `SocketListenerAdapter`, and `Adapter` must derive from `SocketAdapter`.

**The pool must hold `Adapter` objects.** `Accept()` gets a `SocketAdapter*` from the adapter's pool, and the listener converts it to `Adapter&` with `static_cast`. The pool is the port's own: a port that declares its connection type, such as `SocketListenerAdapterESP<N>` with `SocketAdapterESP`, is paired with that connection type. Pairing a listener with an `Adapter` that the pool does not hold is undefined behaviour, and no check can catch it, because the adapter interface returns `SocketAdapter*`. VHAL builds without RTTI, so the listener uses `static_cast` and not `dynamic_cast`.

`Accept(timeoutMs)` sets the adapter's accept timeout to `timeoutMs` before each call, so every call has its own limit. The adapter's errors are passed on as they are: `timeout`, `busy`, `noConnection`, `noInit` and `readError`. The connection that comes back is already open.

Freeing a slot works through the connection. The broker calls the connection's `Close()`, which closes the pooled socket, and the slot is free for the next `Accept()`. A broker that does not call `Close()` keeps the slot, and with every slot open `Accept()` returns `busy`.

`Close()` stops the listener. Connections that were accepted before it stay open until their own `Close()`.

```cpp
#include <Adapter/SocketListenerAdapter.h>
#include <Protocols/Network/Mqtt/SocketListener.h>
#include <Utilities/Result/Result.h>

// Waits up to one second for a client. The connection comes back open, and the broker calls its Close() when the session ends.
Result<Mqtt::SocketListener<>::ConnectionType> AcceptClient(SocketListenerAdapter& adapter) {
	Mqtt::SocketListener<> listener(adapter);
	return listener.Accept(1000U);
}
```

## WebSocket

`Mqtt::WebSocketTransport<Adapter, ReceiveBufferSize>` is a `Transport` over `WebSocketClient`. It carries MQTT in WebSocket binary frames, as MQTT 3.1.1 chapter 6 describes. Header: `#include <Protocols/Network/Mqtt/WebSocketTransport.h>`. The template arguments are the adapter type (default `SocketAdapter`) and the size of the receive buffer in bytes (default 1024).

### Path and scheme

`Mqtt::Client` calls only `Open(host, port)`, and a WebSocket needs a path and a scheme as well. So they are set when the transport is built, and `Open` builds the URL from them:

- The constructor takes the path, `"/mqtt"` by default, and `useTls`. With `useTls` set, the URL is `wss://` and the adapter uses TLS. Otherwise it is `ws://`.
- `Open(host, port)` builds `ws://host:port/path` (or `wss://`) into a fixed buffer. The path is copied, so the caller's string need not stay alive.
- The URI has no effect on the MQTT protocol, so the client never sees it.
- The transport reads the connect timeout from the adapter's `Parameters`, and the CA certificate stays on the adapter as in `SocketTransport`.

### Subprotocol

The client offers `mqtt` and no other subprotocol. The server must select `mqtt` (MQTT-6.0.0-4). If it selects another name, or none, the transport closes the connection with code 1002, and `Open` returns `protocolError`.

### Stream behaviour

- `Write(bytes, timeoutMs)` sends `bytes` as one binary message. The MQTT client writes a PUBLISH as its head and then its payload, so that is two messages. A frame need not match a packet (MQTT-6.0.0-2), so this is allowed. The write waits up to `timeoutMs`, and `0` waits up to the adapter's connect timeout, as with `SocketTransport`.
- `Read(buffer, timeoutMs)` returns the bytes of the received binary messages as one stream. The transport polls the socket only when its receive buffer is empty. Several messages that arrive together queue in the buffer, up to `ReceiveBufferSize` bytes. A message larger than the caller's buffer is returned in pieces over later `Read` calls.
- A message must fit in `ReceiveBufferSize`. A larger one closes the connection with 1009, and `Read` returns `messageTooLong`.
- If the messages that one poll delivers do not all fit in the buffer, the transport closes the connection with 1009 and drops the message that did not fit. `Read` returns `bufferOverflow` after the bytes that were buffered before it. The MQTT client treats this as a lost connection.
- A text message is a protocol violation (MQTT-6.0.0-1). The transport closes the connection with 1003, and `Read` returns `protocolError` after the bytes buffered before the text message.
- A close by the peer returns `noConnection` after the bytes buffered before it. A `Read` with nothing to deliver within `timeoutMs` returns `0`.
- `Close()` runs the WebSocket close handshake. It waits up to the client's close timeout (5000 ms by default) for the peer's close frame, so it can take longer than a `Read` timeout.

The transport holds no heap of its own. The allocator given to the constructor holds the reassembly of incoming messages, as `WebSocketClient` describes. The transport refers to its own callbacks, so it cannot be copied or moved.

The transport belongs to the application, and it must outlive the MQTT client that uses it. The example below builds it with the adapter, the allocator, a random source and the system clock:

```cpp
#include <Adapter/SocketAdapter.h>
#include <Protocols/Network/Mqtt/WebSocketTransport.h>
#include <System/System.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Memory/IAllocator.h>
#include <Utilities/Result/ResultStatus.h>

// The application's entropy source. WebSocketClient needs real entropy for the handshake key and the frame masks.
uint32 HardwareRandomBits();


// A broker link: MQTT in WebSocket frames over wss:// on port 8883, at the path /mqtt.
class BrokerLink {
private:
	Mqtt::WebSocketTransport<> transport;

public:
	BrokerLink(SocketAdapter& adapter, Memory::IAllocator& memory)
		: transport(
			adapter,
			memory,
			[]() -> uint32 {
				return HardwareRandomBits();
			},
			[]() -> uint32 {
				return static_cast<uint32>(System::GetMs());
			},
			"/mqtt",
			true) {
	}

	ResultStatus Open() {
		return transport.Open("broker.example", 8883U);
	}

	Mqtt::WebSocketTransport<>& GetTransport() {
		return transport;
	}
};
```

## Example: A User's Transport

A transport for an application's own byte stream needs no VHAL code. The example below wraps a modem on a UART. The modem driver is the application's, so only its declaration is shown here. Its operations are the ones a modem offers: dial, hang up, send and receive.

```cpp
#include <Protocols/Network/Mqtt/Transport.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <span>

// The application's modem driver. Its definition belongs to the application.
class UartModem {
public:
	ResultStatus Dial(const char* host, uint16 port);
	ResultStatus Hangup();
	bool IsLinked() const;
	ResultStatus Send(std::span<const uint8> bytes, uint32 timeoutMs);
	Result<uint32> Receive(std::span<uint8> buffer, uint32 timeoutMs);
};


// The transport over the modem. It has the five operations of Mqtt::Transport, and it derives from nothing.
class ModemTransport {
public:
	explicit ModemTransport(UartModem& modemRef) : modem(modemRef) {
	}


	ResultStatus Open(const char* host, uint16 port) {
		return modem.Dial(host, port);
	}


	ResultStatus Close() {
		return modem.Hangup();
	}


	bool IsOpen() const {
		return modem.IsLinked();
	}


	ResultStatus Write(std::span<const uint8> bytes, uint32 timeoutMs) {
		return modem.Send(bytes, timeoutMs);
	}


	// The driver reports a timeout as an error. The contract wants Ok(0), so the timeout is mapped here.
	Result<uint32> Read(std::span<uint8> buffer, uint32 timeoutMs) {
		Result<uint32> received = modem.Receive(buffer, timeoutMs);
		if (received.IsErr() && received.Error() == ResultStatus::timeout) {
			return static_cast<uint32>(0);
		}

		return received;
	}


private:
	UartModem& modem;
};


static_assert(Mqtt::Transport<ModemTransport>, "ModemTransport must satisfy Mqtt::Transport");
```

The `static_assert` is the check that the type satisfies the concept. Had `Read()` returned a bare `uint32`, or had `Open()` been missing, the assert would fail with its message. The client takes the transport as a template argument, so no registration is needed. A user's listener follows the same pattern: a `ConnectionType` alias, an `Accept(timeoutMs)` that returns `Result<ConnectionType>`, and a `Close()`.

## Why There Are No Virtual Calls

- A virtual call is resolved at run time through a table of function pointers. The concept is resolved at compile time, with the same call syntax. The compiler checks the call and then emits the code for it.
- A wrapper holds a reference and no state. A transport or a listener is never allocated, so the MQTT code needs no heap to use one.
- A port's own class, passed as the `Adapter` or `ListenerAdapter` argument, names the target of each call at compile time. The compiler can inline the port's code when it can see the object's type. With the base `SocketAdapter`, each call goes through the adapter's virtual functions instead.
- A type that is missing an operation fails at the point of use, with the concept's name in the message. It does not fail at run time, and it does not fail at link time.
- The cost is one instance of the template for each type that is used. A type that is not used adds nothing.

## Tests

`./test.cmd Mqtt` runs these tests of the transports:

- `TestTransport.cpp`: the concept, with a complete transport and one type for each missing or wrong operation, checked by `static_assert`. `SocketTransport` runs over a scripted socket. The tests check that `Open()` and `Close()` reach the adapter, that `Write()` sends every byte and sets its limit before the write, that a write error is passed on, that a read with a timeout of `0` does not wait, that a timeout reads as `0` bytes, that a closed peer reads as `noConnection`, and that a read error is passed on.
- `TestListener.cpp`: the `Listener` concept, with the types that miss a member. `SocketListener` runs over a fake listener adapter. The tests check that the accept timeout is set before each `Accept()`, that reads and writes go through the pooled socket, that `timeout`, `busy` and `noConnection` are passed on, and that `Close()` of a connection frees its slot. `FakeListener` is checked on its own.
- `TestWebSocketTransport.cpp`: `WebSocketTransport` over the shared scripted socket. The tests check the handshake request and its `mqtt` subprotocol, the path and the scheme, the refusal of an answer that selects another subprotocol or none (with the close), `Write` as masked binary frames and its timeout, `Read` as a stream (a message read in pieces, two packets in one frame, one packet over two frames, queued messages, a full buffer, a text frame, a peer close, a timeout of `0`), `Close`, and an `Mqtt::Client` that connects, publishes and receives a PUBLISH.
- `FakeTransport.h` and `FakeListener.h` in `.test/`: the scripted transport and listener that the other tests use. Each one can be told to fail the next call of a kind.
