# Client

The MQTT 3.1.1 client of VHAL. It connects to a server, publishes, subscribes, and receives messages, with one task, no heap, and buffers that are sized at compile time. The client is built from a `ClientBuilder` chain, and every option that the chain does not name is left out of the code.

Header: `#include <Protocols/Network/Mqtt/Client.h>`, with `ClientBuilder.h` and `SubscriptionTable.h` for the builder and the subscription table. The transport comes from `SocketTransport.h`, and the packets from the headers of [Packets](Packets.md).

## Table of Contents

- [What It Is](#what-it-is)
- [Building a Client](#building-a-client)
- [Connecting](#connecting)
- [Publishing](#publishing)
- [Subscribing](#subscribing)
- [Quality of Service 1](#quality-of-service-1)
- [Quality of Service 2](#quality-of-service-2)
- [Session Store](#session-store)
- [Poll and Keep-Alive](#poll-and-keep-alive)
- [Handlers](#handlers)
- [Reconnect](#reconnect)
- [Version 5.0](#version-50)
- [A Complete Example](#a-complete-example)
- [What Comes Next](#what-comes-next)

## What It Is

The client implements the MQTT 3.1.1 core:

- CONNECT and CONNACK.
- PUBLISH at QoS 0, at QoS 1 when the QoS 1 module is built (see [Quality of Service 1](#quality-of-service-1)), and at QoS 2 when the QoS 2 module is built (see [Quality of Service 2](#quality-of-service-2)).
- SUBSCRIBE and UNSUBSCRIBE, each filter with its own handler. The subscriptions take QoS 0, QoS 1 or QoS 2, with the modules.
- The keep-alive, with PINGREQ and PINGRESP.
- DISCONNECT.

With `Version5()` the client speaks MQTT 5.0 instead, with the same calls and the additions in [Version 5.0](#version-50).

It has no task of its own. The application calls `Connect`, `Publish`, `Subscribe`, `Unsubscribe`, `Poll` and `Disconnect` from one task. The client is not thread-safe. Time comes from the clock that the builder names, so the client runs with or without an RTOS.

Nothing is allocated. The receive buffer and the send buffer are `std::array`s whose size is `MaxPacketSize`, and the subscription table, if it is built, is an array of `Subscriptions(count, maxFilterLength)` slots. No exception is thrown.

## Building a Client

The client is a template over a constant expression that returns the builder. The clock is a function that the application writes (see [A Complete Example](#a-complete-example) for the one used there):

```cpp
#include <Adapter/SocketAdapter.h>
#include <Protocols/Network/Mqtt/Client.h>
#include <Protocols/Network/Mqtt/SocketTransport.h>
#include <System/System.h>
#include <Utilities/DataTypes.h>


inline uint32 MonotonicMs() {
	return static_cast<uint32>(System::GetMs());
}


using Client = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder()
		.Transport<Mqtt::SocketTransport<>>()
		.MaxPacketSize(256U)
		.WriteTimeout(1000U)
		.Subscriptions(4U, 64U)
		.Clock<&MonotonicMs>();
}>;
```

| Call | Default | Sets |
|------|---------|------|
| `.Transport<T>()` | None: required | The transport class that the client drives. `T` must satisfy `Mqtt::Transport` (see [Transports](Transports.md)). |
| `.Clock<&Fn>()` | None: required | The function that returns the time in milliseconds as `uint32`. The client takes wrap-safe differences of its values. |
| `.MaxPacketSize(bytes)` | 256 | The size of the receive buffer and the size of the send buffer, each. The receiver refuses a packet larger than the receive buffer. |
| `.WriteTimeout(ms)` | 1000 | The time that one write may take, in milliseconds. |
| `.Subscriptions(count, maxFilterLength)` | `count` 0 (off), `maxFilterLength` 64 | The subscription table: room for `count` subscriptions, each with a filter of at most `maxFilterLength` bytes. |
| `.Reconnect(initialDelayMs, maximumDelayMs)` | Off; 1000 and 60000 ms when on | The reconnect module, which connects again after a loss, with a doubling backoff (see [Reconnect](#reconnect)). |
| `.QualityOfService(quality, inFlight)` | `AtMostOnce` (off), `inFlight` 4 | The highest quality of service that the client builds. `AtMostOnce` builds no QoS 1 or QoS 2 code and no table. `AtLeastOnce` builds QoS 1 and an outbound table of `inFlight` entries, from 1 to 65534. `ExactlyOnce` builds QoS 2 too, and an inbound table of `inFlight` entries (see [Quality of Service 2](#quality-of-service-2)). |

The options are read at compile time. The builder is evaluated as a constant expression, so the client's sizes and flags are constants of the type. A builder method that is not called leaves its default, and the feature that the default turns off is not compiled.

`Subscriptions()` is opt-in. With the default count of 0, the subscription table has no members, `Subscribe` and `Unsubscribe` do not compile, and the client holds no table and no filter buffer. A client that only publishes does not pay for the subscriptions.

The size of a client with no subscriptions is pinned by `TestClientSubscribe.cpp`. On a 64-bit host, its `sizeof` is 608 bytes, measured with GCC 15.2 at the commit named in that test. The test asserts that a table of four slots with 64-byte filters costs at least 256 bytes more than that. The exact figure of a given build is the one the compiler gives. On a 32-bit host the test does not check the 608 bytes.

A mistake in the chain fails the build. Each message begins with `MQTT: `:

| Mistake | Message |
|---------|---------|
| No `.Transport<T>()` | `MQTT: Transport<T>() is missing: give the transport class, for example .Transport<Mqtt::SocketTransport<>>()` |
| No `.Clock<&fn>()` | `MQTT: Clock<&fn>() is missing: the client reads its time from it, for example .Clock<&NowMs>()` |
| A `T` that is not a transport | `MQTT: Transport<T>() needs a type that satisfies Mqtt::Transport: Open, Close, IsOpen, Write and Read with the signatures of Transport.h` |
| `.MaxPacketSize(bytes)` below the smallest CONNECT packet | `MQTT: MaxPacketSize() is below the smallest CONNECT packet, which is 14 bytes` |
| `.Subscriptions()` with a filter length outside 1 to 65535 | `MQTT: Subscriptions() needs a maxFilterLength from 1 to 65535 bytes, the longest UTF-8 string of the protocol` |
| `.QualityOfService(AtLeastOnce, inFlight)` with `inFlight` 0 or above 65534 | `MQTT: QualityOfService(AtLeastOnce) needs an inFlight from 1 to 65534 entries` |
| `.QualityOfService(ExactlyOnce, inFlight)` with `inFlight` 0 or above 65534 | `MQTT: QualityOfService(ExactlyOnce) needs an inFlight from 1 to 65534 entries` |
| `.Reconnect(initialDelayMs, maximumDelayMs)` with `initialDelayMs` 0 | `MQTT: Reconnect() needs an initialDelayMs of at least 1 millisecond` |
| `.Reconnect(initialDelayMs, maximumDelayMs)` with `maximumDelayMs` below `initialDelayMs` | `MQTT: Reconnect() needs a maximumDelayMs that is not below initialDelayMs` |
| `Subscribe()` with no table | `MQTT: Subscribe() needs a subscription table: give the builder .Subscriptions(count)` |
| `Unsubscribe()` with no table | `MQTT: Unsubscribe() needs a subscription table: give the builder .Subscriptions(count)` |

## Connecting

`Connect(host, port, options)` opens the transport to `host` and `port`, sends CONNECT, and waits for the CONNACK. `ConnectOptions` has these fields:

| Field | Default | Meaning |
|-------|---------|---------|
| `clientIdentifier` | Empty | The Client Identifier. Its bytes must be a UTF-8 string of at most 65535 bytes, or `Connect` returns `invalidData`. |
| `cleanSession` | `true` | The Clean Session flag (MQTT 3.1.2.4). With `false`, a store that keeps the session resumes it (see [Session Store](#session-store)). |
| `keepAliveSeconds` | 60 | The Keep Alive in seconds (MQTT 3.1.2.10). 0 turns the keep-alive off. |
| `userName` | None | The user name, when one is given. |
| `password` | None | The password, when one is given. |
| `will` | None | The Will Message (`Mqtt::Will`: topic, message, QoS, retain) that the server publishes when the connection ends without a DISCONNECT (MQTT 3.1.2.5). The CONNECT carries a copy, so the views need to stay valid only during `Connect`. Its QoS is the server's delivery QoS and does not need the client's QoS module. The whole CONNECT must fit `MaxPacketSize`. |
| `timeoutMs` | 5000 | How long `Connect` waits for the CONNACK. |

`Connect` returns:

| Status | Meaning |
|--------|---------|
| `ok` | The server accepted the connection (CONNACK code 0). |
| `busy` | The client is already connected, or the call is made from a message handler. Nothing is sent. |
| `timeout` | No CONNACK arrived in time. |
| `protocolError` | The first packet was not a CONNACK, or the CONNACK breaks a MUST: a Session Present with a non-zero code, or a Session Present with Clean Session set (MQTT-3.2.2-1). A reserved code also returns it. |
| `notSupported`, `invalidParameter`, `serviceUnavailable`, `authenticationFailed`, `authorizationFailed` | The server refused the connection with the code of the table below. |
| Any other | The transport's error, or the error of the packet decoder. |

The CONNACK return codes map to the statuses as follows (MQTT 3.1.1 section 3.2.2.3, Table 3.1):

| Code | Status |
|------|--------|
| 0 | `ok` |
| 1, unacceptable protocol level | `notSupported` |
| 2, identifier rejected | `invalidParameter` |
| 3, server unavailable | `serviceUnavailable` |
| 4, bad user name or password | `authenticationFailed` |
| 5, not authorized | `authorizationFailed` |
| 6 to 255, reserved | `protocolError` |

A refused connection, and every error after the transport opened, closes the transport. A CONNECT that does not fit the send buffer returns `bufferOverflow`, and the transport is closed. A transport that fails to open returns its error, and nothing is sent.

`IsConnected()` is true from a successful `Connect` until the connection closes.

## Publishing

`Publish(topic, payload, retain)` sends one PUBLISH at QoS 0. `retain` is `false` by default.

- The head, which is the fixed header and the topic, is written into the send buffer. The payload is written from the caller's span with a second write. A payload larger than `MaxPacketSize` is therefore sent in full, in two writes.
- An empty payload is not written. Only the head goes out.
- A head that does not fit the send buffer returns the encoder's error, and nothing is sent.
- A write that fails closes the connection and returns the error.
- A call when the client is not connected returns `noConnection`.

The payload's bytes must stay valid until `Publish` returns.

## Subscribing

`Subscribe(filter, handler, timeoutMs)` subscribes to a Topic Filter at QoS 0 (MQTT 3.1.1 section 3.8). `Unsubscribe(filter, timeoutMs)` removes it (section 3.10). The timeout is 5000 ms by default. Both need the subscription table: without `Subscriptions()` in the builder they do not compile.

`Subscribe` waits for the SUBACK with its Packet Identifier. While it waits, the client receives the other packets as `Poll` does. The slot is active from the moment the SUBSCRIBE is sent, because the server may send matching PUBLISH packets before the SUBACK (section 3.8.4). The filter is copied into the slot, so the caller's string need not outlive the call.

`Subscribe` returns:

| Status | Meaning |
|--------|---------|
| `ok` | The SUBACK granted QoS 0. The slot stays subscribed. |
| `nack` | The SUBACK returned 0x80: the server refused the filter. The slot is freed, and the connection stays open. |
| `protocolError` | The SUBACK granted QoS 1 or 2 to a request for QoS 0, which the client does not accept (MQTT-3.8.4-5 and MQTT-3.8.4-6). A SUBACK with another Packet Identifier, or with a number of return codes other than one, is also a protocol error (MQTT-3.8.4-2 and MQTT-3.8.4-5). The connection is closed in each case. |
| `timeout` | No SUBACK arrived in time. The connection is closed. |
| `invalidParameter` | The filter is not a valid Topic Filter, or the handler is empty. Nothing is sent. |
| `outOfRange` | The filter is longer than `maxFilterLength`. Nothing is sent. |
| `filled` | Every slot is in use. Nothing is sent. |
| `noConnection` | The client is not connected. |
| `busy` | The call is made from a message handler. |

An error of the wait closes the connection too. The table is then cleared, and the caller subscribes again after the next `Connect`.

A SUBSCRIBE for a filter that is already subscribed replaces that subscription. The handler is replaced, and the packet is sent again (section 3.8.4).

`Unsubscribe` checks the filter against the subscribed ones, character by character. A filter that is not subscribed returns `notFound`, and nothing is sent. Otherwise it sends UNSUBSCRIBE and waits for the UNSUBACK for `timeoutMs`, and it returns `ok` when the UNSUBACK arrives. A timeout closes the connection and returns `timeout`. Its other statuses are `noConnection`, `busy` and the write errors. The slot stays active until the UNSUBACK arrives, because the server may still deliver messages until then (section 3.10.4). A message in between reaches the handler.

**Dispatch.** An incoming PUBLISH goes to each active subscription whose filter matches its topic, and each one is called once. Where filters overlap, for example `a/+` and `a/#` for the topic `a/b`, each matching handler is called once. The catch-all handler of `SetMessageHandler` is called only when no subscription matches. Without a catch-all, such a message is dropped, and the connection stays open.

**The catch-all.** `SetMessageHandler(handler)` sets it. An empty handler removes it. The catch-all works without any subscriptions.

**The table is cleared on every close.** Each path that ends the connection clears every subscription and the pending acknowledgement, so after a new `Connect` the table is empty and the caller subscribes again.

## Quality of Service 1

QoS 1 is a module. The builder turns it on with `.QualityOfService(Mqtt::QualityOfService::AtLeastOnce, inFlight)`, and a client that does not name it has no QoS 1 code, no in-flight table and no delivery handler, so its size is the size of the core. The module costs the in-flight table of `inFlight` entries and the delivery handler.

**Publishing.** `Publish(topic, payload, options)` takes a `Client::PublishOptions` with the `quality` and the `retain` flag, and it returns a `Result<uint16>` with the Packet Identifier. At QoS 0 the identifier is 0. At QoS 1 the call takes a free entry, and it returns `filled` when there is none. It takes a Packet Identifier that no entry holds, which is not reused while its exchange is open (MQTT 3.1.1 section 2.3.1), sends the PUBLISH as the QoS 0 path does, and returns the identifier (section 4.3.2).

The default store does not copy the payload. Within one connection nothing is resent. After a reconnect with Clean Session 0, a store that keeps the session (see [Session Store](#session-store)) resends its entries (section 4.4), and `MemorySessionStore` keeps the payloads for that. A QoS 1 entry holds the identifier only. With the QoS 2 module, each entry also holds its state (see [Quality of Service 2](#quality-of-service-2)).

A quality above the one the builder built returns `notSupported`, with nothing sent. The quality is a value of the call, so the refusal is at run time.

**Acknowledgements.** A PUBACK for a QoS 1 entry in flight frees it, and the delivery handler is called with `ok`. A PUBACK for an identifier that is not in flight closes the connection with `protocolError`, and so does a PUBACK for a QoS 2 entry. The spec states no rule for that case. The client follows its rule for an acknowledgement that nothing awaits (section 4.8).

**The delivery handler.** `SetDeliveryHandler(handler)` sets the handler of the outcomes. When a close comes, each entry still in flight is reported with `noConnection` and freed. The handler has the reentrancy of the message handlers: `Publish` and `Disconnect` are allowed, and `Subscribe`, `Unsubscribe`, `Poll`, `Connect` and `Flush` return `busy`.

**Flush.** `Flush(timeoutMs)` receives until the in-flight table is empty. It returns:

| Status | Meaning |
|--------|---------|
| `ok` | Every PUBLISH in flight has its PUBACK, or its PUBCOMP at QoS 2. |
| `timeout` | The time passed with an entry still in flight. The connection stays open, and the entry stays in flight, because the acknowledgement may still come. |
| `noConnection` | The client is not connected, or a close came while it waited. |
| `busy` | The call is made from a message handler. |
| The close's status | A protocol error or a transport error closed the connection. |

**Subscribing at QoS 1.** `Subscribe(filter, handler, quality, timeoutMs)` requests the quality. A grant lower than the request is `ok`, and the messages then come at the lower quality. A grant above the request closes the connection with `protocolError`. The three-argument `Subscribe` is QoS 0.

**Incoming messages.** A PUBLISH at QoS 1 is dispatched, and the PUBACK with its identifier is sent after the dispatch (section 4.3.2). A PUBLISH with the DUP flag set is dispatched too: after a PUBACK, a PUBLISH with the same identifier is a new publication, so a duplicate is at-least-once and is delivered again. If a message handler closes the connection, no PUBACK is sent. A PUBLISH at QoS 2 is a protocol error unless the QoS 2 module is built (see [Quality of Service 2](#quality-of-service-2)).

```cpp
#include <Adapter/SocketAdapter.h>
#include <Protocols/Network/Mqtt/Client.h>
#include <Protocols/Network/Mqtt/SocketTransport.h>
#include <System/System.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <span>


// The clock of the client, in milliseconds, from the low 32 bits of the system count.
inline uint32 MonotonicMs() {
	return static_cast<uint32>(System::GetMs());
}


using Client = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder()
		.Transport<Mqtt::SocketTransport<>>()
		.Subscriptions(2U, 32U)
		.QualityOfService(Mqtt::QualityOfService::AtLeastOnce, 4U)
		.Clock<&MonotonicMs>();
}>;


// The outcome of a QoS 1 PUBLISH: ok for its PUBACK, noConnection when a close left it unacknowledged. The application records it here.
void OnDelivery(uint16 packetIdentifier, ResultStatus status) {
	(void)packetIdentifier;
	(void)status;
}


// Connects, publishes one reading at QoS 1, and waits up to 2 seconds for its PUBACK. The caller reconnects after an error.
ResultStatus PublishReading(SocketAdapter& adapter) {
	Mqtt::SocketTransport<> transport(adapter);
	Client client(transport);

	Client::ConnectOptions connectOptions;
	connectOptions.clientIdentifier = "sensor-kitchen";
	ResultStatus status = client.Connect("broker.example", 1883U, connectOptions);
	if (status != ResultStatus::ok) {
		return status;
	}

	client.SetDeliveryHandler(&OnDelivery);

	const std::array<uint8, 2> reading{ 0x32U, 0x31U };
	Client::PublishOptions publishOptions;
	publishOptions.quality = Mqtt::QualityOfService::AtLeastOnce;
	Result<uint16> identifier = client.Publish("sensor/kitchen/temp", std::span<const uint8>(reading), publishOptions);
	if (identifier.IsErr()) {
		return identifier.Error();
	}

	return client.Flush(2000U);
}
```

## Quality of Service 2

QoS 2 is a module of its own, built on the QoS 1 module. The builder turns it on with `.QualityOfService(Mqtt::QualityOfService::ExactlyOnce, inFlight)`. A client built with `AtLeastOnce` has no QoS 2 code and no inbound table, and a client that does not name a quality has neither table.

The outbound table holds the QoS 1 and QoS 2 entries, so `inFlight` is the number of PUBLISH packets at QoS 1 or 2 that may wait for their acknowledgement at once. The inbound table holds the Packet Identifiers of the server's QoS 2 messages that wait for their PUBREL, and it has `inFlight` entries too. An outbound entry costs one byte of state. MQTT 3.1.1 has no receive maximum, so `inFlight` is the bound on the server's QoS 2 messages: the message that would take an entry beyond it closes the connection with `filled`.

**Publishing.** `Publish(topic, payload, options)` with `quality` set to `ExactlyOnce` takes an entry and returns its Packet Identifier, as the QoS 1 call does, and it returns `filled` when no entry is free. The entry then waits for its PUBREC (MQTT 3.1.1 section 4.3.3).

**The outbound flow.** A PUBREC for the entry makes the client send a PUBREL with the same Packet Identifier, and the entry then waits for its PUBCOMP. The PUBREL is not sent again, and the PUBLISH is not sent again after it (section 4.3.3). The PUBCOMP frees the entry and calls the delivery handler with `ok`. If the PUBREL cannot be written, the connection closes, as any failed write does.

The spec gives no rule for these, so the client closes the connection with `protocolError`, as it does for an acknowledgement that nothing awaits (section 4.8):

- a PUBREC for an identifier that is not in flight;
- a PUBREC for a QoS 1 entry, which waits for its PUBACK;
- a PUBREC for an entry that already waits for its PUBCOMP;
- a PUBCOMP for an entry that does not wait for it;
- a PUBACK for a QoS 2 entry: section 3.4 says a PUBACK answers a PUBLISH at QoS 1.

Every close reports each entry still in flight, in either state, with `noConnection`.

**Packet Identifiers.** An identifier in flight at either quality is skipped until its PUBACK or PUBCOMP (section 2.3.1). The identifiers of the server's messages are the server's own, so they do not block the client's.

**Incoming messages.** A QoS 2 PUBLISH from the server is dispatched once. Its identifier is stored, the message goes to the handlers, and then a PUBREC with the same identifier is sent (section 4.3.3). An identifier that the inbound table already holds is a resend: the message is not dispatched again, and a PUBREC is sent again. The DUP flag does not decide this, the identifier does. A full inbound table closes the connection with `filled`, before anything is dispatched.

A PUBREL frees its identifier when the table holds it, and it always gets a PUBCOMP with the same identifier, so a PUBREL for an identifier that is not held is answered too. After the PUBCOMP, a PUBLISH with that identifier is a new message. If a message handler closes the connection, no PUBREC is sent.

A close clears the inbound table, unless the store keeps the session and the connection had Clean Session 0. Without such a store nothing survives the connection, so after a reconnect the same identifier is a new message (see [Session Store](#session-store)).

**Subscribing at QoS 2.** `Subscribe(filter, handler, Mqtt::QualityOfService::ExactlyOnce, timeoutMs)` requests QoS 2. A grant of 0, 1 or 2 up to the request is `ok`, and the messages come at the granted quality. A grant above the request closes the connection with `protocolError`.

```cpp
#include <Adapter/SocketAdapter.h>
#include <Protocols/Network/Mqtt/Client.h>
#include <Protocols/Network/Mqtt/SocketTransport.h>
#include <System/System.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <span>


// The clock of the client, in milliseconds, from the low 32 bits of the system count.
inline uint32 MonotonicMs() {
	return static_cast<uint32>(System::GetMs());
}


using Client = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder()
		.Transport<Mqtt::SocketTransport<>>()
		.QualityOfService(Mqtt::QualityOfService::ExactlyOnce, 4U)
		.Clock<&MonotonicMs>();
}>;


// The outcome of a QoS 2 PUBLISH: ok for its PUBCOMP, noConnection when a close left it unacknowledged.
void OnDelivery(uint16 packetIdentifier, ResultStatus status) {
	(void)packetIdentifier;
	(void)status;
}


// Connects, publishes one command at QoS 2, and waits up to 2 seconds for its PUBCOMP. The caller reconnects after an error.
ResultStatus PublishCommand(SocketAdapter& adapter) {
	Mqtt::SocketTransport<> transport(adapter);
	Client client(transport);

	Client::ConnectOptions connectOptions;
	connectOptions.clientIdentifier = "dosing-pump";
	ResultStatus status = client.Connect("broker.example", 1883U, connectOptions);
	if (status != ResultStatus::ok) {
		return status;
	}

	client.SetDeliveryHandler(&OnDelivery);

	const std::array<uint8, 2> command{ 0x31U, 0x30U };
	Client::PublishOptions publishOptions;
	publishOptions.quality = Mqtt::QualityOfService::ExactlyOnce;
	Result<uint16> identifier = client.Publish("pump/command", std::span<const uint8>(command), publishOptions);
	if (identifier.IsErr()) {
		return identifier.Error();
	}

	return client.Flush(2000U);
}
```

## Session Store

The session store keeps the state of the QoS 1 and QoS 2 messages: each outbound entry with its state, and the Packet Identifiers of the server's inbound QoS 2 messages. It is a type that satisfies the `Mqtt::ClientSessionStore` concept (`ClientSessionStore.h`). Like the transport, the check is at compile time, and the client calls the store's members by name, with no virtual call. A store that misses a member fails the build, with the message that names the concept.

The concept has these members. Each rule is in the header:

- `AddOutbound(entry)`, `GetOutboundState(identifier)`, `SetOutboundState(identifier, state)`, `RemoveOutbound(identifier)`: the outbound entries. An identifier 0, or one that an entry holds, is `invalidParameter`. A full store is `filled`.
- `GetOutboundCount()` and `GetOutbound(index)`: the entries in the order they were added, which a resend after a reconnect needs (MQTT 3.1.1 section 4.6).
- `AddInbound(identifier)`, `HasInbound(identifier)`, `RemoveInbound(identifier)`: the inbound QoS 2 identifiers.
- `Clear()`, and `static constexpr bool keepsSession`.

**The default store** is `ConnectionSessionStore<outbound, inbound>`, which is used when the builder has no `SessionStore<Store>()`. It lives for one connection: `keepsSession` is false, so a close reports each entry in flight with `noConnection` and clears the store. It keeps no copies of the topics or payloads. Its RAM is 2 bytes per outbound entry, one state byte per entry when the QoS 2 module is built, and 2 bytes per inbound identifier. A part with a count of 0 takes no RAM, and a client without QoS 1 or QoS 2 has no store.

**A store of your own** is a class with the members above. It is passed to the builder with `SessionStore<Store>()`, which checks the concept, and it is used only by the QoS 1 and QoS 2 modules, so the builder refuses it with `QualityOfService()` at `AtMostOnce`. With a store of its own, the `inFlight` argument of `QualityOfService()` is ignored, and the store's own capacity rules apply. The example is a store in RAM, with four outbound entries and four inbound identifiers. A flash store keeps the same fields in its own layout instead.

```cpp
#include <Protocols/Network/Mqtt/ClientSessionStore.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <optional>


// A session store of the user's own, in RAM. Its rules are the ones of ClientSessionStore.h.
class SmallSessionStore {
public:
	static constexpr bool keepsSession = false;


private:
	struct Outbound {
		uint16 identifier = 0U;
		Mqtt::OutboundState state = Mqtt::OutboundState::AwaitingAcknowledge;
	};

	std::array<Outbound, 4U> outbound{};
	std::array<uint16, 4U> inbound{};


public:
	ResultStatus AddOutbound(const Mqtt::OutboundEntry& entry) {
		if (entry.packetIdentifier == 0U || FindOutbound(entry.packetIdentifier) != outbound.size()) {
			return ResultStatus::invalidParameter;
		}

		std::size_t index = GetOutboundCount();
		if (index == outbound.size()) {
			return ResultStatus::filled;
		}

		outbound[index] = Outbound{ entry.packetIdentifier, entry.state };
		return ResultStatus::ok;
	}


	std::optional<Mqtt::OutboundState> GetOutboundState(uint16 packetIdentifier) const {
		std::size_t index = FindOutbound(packetIdentifier);
		if (index == outbound.size()) {
			return std::nullopt;
		}

		return outbound[index].state;
	}


	void SetOutboundState(uint16 packetIdentifier, Mqtt::OutboundState state) {
		std::size_t index = FindOutbound(packetIdentifier);
		if (index != outbound.size()) {
			outbound[index].state = state;
		}
	}


	void RemoveOutbound(uint16 packetIdentifier) {
		std::size_t index = FindOutbound(packetIdentifier);
		if (index == outbound.size()) {
			return;
		}

		for (std::size_t position = index; position + 1U < outbound.size(); position++) {
			outbound[position] = outbound[position + 1U];
		}

		outbound[outbound.size() - 1U] = Outbound{};
	}


	std::size_t GetOutboundCount() const {
		std::size_t count = 0U;
		while (count < outbound.size() && outbound[count].identifier != 0U) {
			count++;
		}

		return count;
	}


	Mqtt::OutboundEntry GetOutbound(std::size_t index) const {
		Mqtt::OutboundEntry entry;
		if (index < GetOutboundCount()) {
			entry.packetIdentifier = outbound[index].identifier;
			entry.state = outbound[index].state;
			entry.quality = entry.state == Mqtt::OutboundState::AwaitingAcknowledge ? Mqtt::QualityOfService::AtLeastOnce : Mqtt::QualityOfService::ExactlyOnce;
		}

		return entry;
	}


	ResultStatus AddInbound(uint16 packetIdentifier) {
		if (packetIdentifier == 0U || HasInbound(packetIdentifier)) {
			return ResultStatus::invalidParameter;
		}

		for (uint16& slot : inbound) {
			if (slot == 0U) {
				slot = packetIdentifier;
				return ResultStatus::ok;
			}
		}

		return ResultStatus::filled;
	}


	bool HasInbound(uint16 packetIdentifier) const {
		for (uint16 slot : inbound) {
			if (slot == packetIdentifier && packetIdentifier != 0U) {
				return true;
			}
		}

		return false;
	}


	void RemoveInbound(uint16 packetIdentifier) {
		for (uint16& slot : inbound) {
			if (slot == packetIdentifier && packetIdentifier != 0U) {
				slot = 0U;
			}
		}
	}


	void Clear() {
		outbound.fill(Outbound{});
		inbound.fill(0U);
	}


private:
	std::size_t FindOutbound(uint16 packetIdentifier) const {
		if (packetIdentifier == 0U) {
			return outbound.size();
		}

		for (std::size_t index = 0U; index < outbound.size(); index++) {
			if (outbound[index].identifier == packetIdentifier) {
				return index;
			}
		}

		return outbound.size();
	}
};


static_assert(Mqtt::ClientSessionStore<SmallSessionStore>, "SmallSessionStore must satisfy Mqtt::ClientSessionStore");
```

Pass it to the builder as `Mqtt::ClientBuilder().Transport<Mqtt::SocketTransport<>>().QualityOfService(Mqtt::QualityOfService::ExactlyOnce).SessionStore<SmallSessionStore>().Clock<&NowMs>()`.

**The RAM store that keeps the session** is `MemorySessionStore<outbound, inbound, maxTopic, maxPayload>` (`MemorySessionStore.h`), with `keepsSession` true. It copies each outbound topic and payload into its own RAM, so a resend after a reconnect sends the same PUBLISH again, and it allocates nothing. Its four template arguments are its whole RAM: each outbound entry holds up to `maxTopic` bytes of topic and `maxPayload` bytes of payload, plus a few bytes of state, and each inbound identifier takes 2 bytes. A topic or payload longer than its bound returns `outOfRange`, and nothing is kept. The store lives in the client object, so it survives a reconnect while the client lives. It does not survive a reboot: for that, the EBDB store below keeps the same state in flash.

**The EBDB store** is `EbdbSessionStore<outbound, messageBytes, inbound>` (`EbdbSessionStore.h`). It keeps the session in an EBDB tree (`Utilities/Database/Ebdb`), so a resume after a reboot sends the same PUBLISH packets again. The header includes EBDB, so only a program that names the store in `SessionStore<EbdbSessionStore<...>>()` compiles it, and the MQTT headers do not include EBDB.

- **The RAM mirror and the write-through.** The store holds a `MemorySessionStore` with the same capacities, and serves every read from it, so the views of `GetOutbound` follow the same rules. Each change is also written to the tree in one batch before the call returns: `AddOutbound`, `SetOutboundState`, `RemoveOutbound`, `AddInbound`, `RemoveInbound`, `Clear` and `SetIdentity`. The store keeps the session, so `keepsSession` is true.
- **`Load()` before `Connect`.** The application calls `Load()` after it opens the database, and before the client's first `Connect`. `Load` reads the identity key, the outbound entries in their order, and the inbound identifiers into the RAM mirror. A tree that does not exist yet is an empty session. Before a `Load` that succeeds, every change is refused with `noInit`, so the store never writes over a tree it has not read.
- **The store is given to the client by value.** Build the store, call `Load()`, and then pass `std::move(store)` to the client's constructor. The client keeps the moved store for its life. A move copies the store's RAM mirror, so the store is built once, before the client.
- **`GetPersistenceStatus()`.** The `void` members cannot report a failed write. A failure sets the persistence status, which keeps the status of the first failed write until the next `Load()`, and the RAM state stays correct for this boot. `AddOutbound` and `AddInbound` return their status instead. A failed write removes the entry from RAM again, so `Publish` returns the error and nothing is sent: the message was not stored, so it is not sent without its record. The store is moved into the client, so the application reads the status through the client: `client.GetSessionStore().GetPersistenceStatus()`, for example after each `Poll` or before a shutdown. If one of those writes is lost, the entry comes back in its earlier state after a reboot, and its PUBLISH is resent with DUP 1, which MQTT allows.
- **The record layout (format version 1).** Keys are bytes, and integers are big-endian. Key `0x00` is the identity, 4 bytes, absent until the first `SetIdentity`. Key `0x01` followed by a 4-byte sequence number is an outbound entry. Its value holds the packet identifier (2 bytes), the QoS (1), the state (1), the retain flag (1), the topic length (2), the topic, and the payload. Key `0x02` followed by a 2-byte identifier is an inbound QoS 2 identifier, with an empty value. Key `0x03` is the format version, 1. The sequence number grows with each `AddOutbound`, so the keys keep the order of the entries. `Load` sets the next number to the highest one found plus 1, so a number is not used twice in a session.
- **Sizes.** A record takes at most `maximumRecordBytes`, which is 7 plus two times `messageBytes`. The database's `maximumValueBytes` must be at least that. A topic and a payload are each at most `messageBytes` long, and a longer one returns `outOfRange` before anything is written. The database keeps a longer record in overflow pages, so the inline limit does not bound the store. Keys take 5 bytes, so `maximumKeyBytes` must be at least 5.
- **The flash cost.** Each change is one batch and one commit. A QoS 1 publish costs two batches: its `AddOutbound` when it is sent, and its `RemoveOutbound` when its PUBACK arrives. A QoS 2 publish costs three: its `AddOutbound`, its `SetOutboundState` when its PUBREC arrives, and its `RemoveOutbound` when its PUBCOMP arrives. An inbound QoS 2 message costs two: its `AddInbound`, and its `RemoveInbound` when its PUBREL arrives. `Clear` is one batch for all its keys.

The example opens the database on the device's `IFileSystem`, creates it on the first boot, loads the store and connects with Clean Session 0. The arena is `Ebdb::Database::RequiredArenaBytes(config)` bytes, aligned for 16 bytes, and the cursor workspace is `2 * maximumKeyBytes` bytes. Both must outlive the client.

```cpp
#include <Adapter/SocketAdapter.h>
#include <Protocols/Network/Mqtt/Client.h>
#include <Protocols/Network/Mqtt/EbdbSessionStore.h>
#include <Protocols/Network/Mqtt/SocketTransport.h>
#include <System/System.h>
#include <Utilities/Database/Ebdb/Database.h>
#include <Utilities/DataTypes.h>
#include <Utilities/FileSystem/Contract/IFileSystem.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <span>
#include <utility>


inline uint32 MonotonicMs() {
	return static_cast<uint32>(System::GetMs());
}


// The store of the session: four outbound entries, each with a topic and a payload of up to 64 bytes, and four inbound QoS 2 identifiers.
using PersistentStore = Mqtt::EbdbSessionStore<4U, 64U, 4U>;


// A client with QoS 2 whose session survives a reboot.
using PersistentClient = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder()
		.Transport<Mqtt::SocketTransport<>>()
		.QualityOfService(Mqtt::QualityOfService::ExactlyOnce, 4U)
		.SessionStore<PersistentStore>()
		.Clock<&MonotonicMs>();
}>;


// The database's configuration. Its maximumValueBytes reaches PersistentStore::maximumRecordBytes (135 bytes).
inline Ebdb::Config PersistentConfig() {
	Ebdb::Config config;
	config.maximumKeyBytes = 16U;
	config.maximumValueBytes = 256U;
	return config;
}


// Opens the database, or creates it on the first boot.
inline Result<Ebdb::Database> OpenOrCreate(IFileSystem& fileSystem, std::span<uint8> arena) {
	const Ebdb::Config config = PersistentConfig();
	Result<Ebdb::Database> opened = Ebdb::Database::Open(fileSystem, "MQTT", config, arena);
	if (opened.IsOk() || opened.Error() != ResultStatus::noSuchFileOrDirectory) {
		return opened;
	}

	return Ebdb::Database::Create(fileSystem, "MQTT", config, 0x4D515454U, arena);
}


// Loads the session and connects with Clean Session 0. The session of the last boot is resent by Connect, when the server has it.
ResultStatus RunPersistentSession(IFileSystem& fileSystem, std::span<uint8> arena, std::span<uint8> workspace,
	Mqtt::SocketTransport<>& transport)
{
	Result<Ebdb::Database> database = OpenOrCreate(fileSystem, arena);
	if (!database.IsOk()) {
		return database.Error();
	}

	PersistentStore store(database.Value(), "sessions", workspace);
	const ResultStatus loaded = store.Load();
	if (loaded != ResultStatus::ok) {
		return loaded;
	}

	PersistentClient client(transport, std::move(store));
	PersistentClient::ConnectOptions options;
	options.clientIdentifier = "device-7";
	options.cleanSession = false;
	const ResultStatus connected = client.Connect("broker.example", 1883U, options);
	if (connected != ResultStatus::ok) {
		return connected;
	}

	const std::array<uint8, 3> payload = { 1U, 2U, 3U };
	PersistentClient::PublishOptions publishOptions;
	publishOptions.quality = Mqtt::QualityOfService::ExactlyOnce;
	const Result<uint16> published = client.Publish("sensor/temperature", payload, publishOptions);
	if (!published.IsOk()) {
		return published.Error();
	}

	return client.Poll(0U);
}
```

**Resume** (MQTT 3.1.1 sections 3.1.2.4, 3.2.2.2, 4.1, 4.4 and 4.6):

```cpp
#include <Adapter/SocketAdapter.h>
#include <Protocols/Network/Mqtt/Client.h>
#include <Protocols/Network/Mqtt/MemorySessionStore.h>
#include <Protocols/Network/Mqtt/SocketTransport.h>
#include <System/System.h>
#include <Utilities/DataTypes.h>


inline uint32 MonotonicMs() {
	return static_cast<uint32>(System::GetMs());
}


// A client whose session survives a close with Clean Session 0: four outbound entries with a topic of up to 32 bytes and a payload of up to 64
// bytes each, and four inbound QoS 2 identifiers.
using ResumingClient = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder()
		.Transport<Mqtt::SocketTransport<>>()
		.QualityOfService(Mqtt::QualityOfService::ExactlyOnce, 4U)
		.SessionStore<Mqtt::MemorySessionStore<4U, 4U, 32U, 64U>>()
		.Clock<&MonotonicMs>();
}>;


static_assert(Mqtt::ClientSessionStore<Mqtt::MemorySessionStore<4U, 4U, 32U, 64U>>);
```

**Resume** (MQTT 3.1.1 sections 3.1.2.4, 3.2.2.2, 4.1, 4.4 and 4.6):

- **The Clean Session flag.** A close keeps the session only when the store keeps it and the connection had Clean Session 0 (MQTT-3.1.2-4). Any other close reports each entry in flight with `noConnection`, in the order it was added, and clears the store (MQTT 3.1.1 section 4.1). The default store never keeps the session. A `Connect` with Clean Session 1 discards a kept session before CONNECT is sent (MQTT-3.1.2-6): each kept entry is reported with `noConnection`, and the store and the subscriptions are cleared.
- **The identity of the session.** A store that keeps the session also keeps an identity key: a hash of the host, the port, the Client Identifier and the User Name of the `Connect` that made it (`GetIdentity` and `SetIdentity`, rule 8 of `ClientSessionStore.h`). A `Connect` with Clean Session 0 whose key differs discards the kept session before CONNECT is sent, as Clean Session 1 does. So the kept messages go only to the server and the identity that had them.
- **Session Present 1.** After an accepted CONNACK, the client resends its kept entries in the order they were first sent (section 4.6). An entry that waits for its PUBACK or PUBREC goes out as a PUBLISH with DUP 1, with the same Packet Identifier, topic, payload, QoS and retain (MQTT-4.4.0-1, MQTT-3.3.1-1). An entry that waits for its PUBCOMP goes out as a PUBREL. Then `Connect` returns `ok`. A write that fails during the resend closes the connection, and `Connect` returns the error. The entries stay kept, so the next `Connect` resends them again.
- **Session Present 0.** The server has no session (MQTT-3.2.2-3). Section 3.2.2.2 lets the client choose to proceed with the session or to disconnect, and this client proceeds with a new one: each kept entry is reported with `noConnection`, and the store is cleared.
- **The subscriptions.** A close with Clean Session 0 keeps the subscription table, because the server keeps the subscriptions of that session (MQTT-3.1.2-5). The acknowledgement that a call awaited is dropped. A slot whose SUBSCRIBE got no SUBACK is kept too, since the server may hold it. A Clean Session 1 close clears the table, and so does a `Connect` with Clean Session 1 or with Session Present 0. The default store keeps the subscriptions with Clean Session 0 as well, although it ends the session.
- **The inbound QoS 2 identifiers.** With a store that keeps the session, a PUBLISH that the server resends with a kept identifier is not dispatched again, and it gets a PUBREC. Its PUBREL gets a PUBCOMP and frees the identifier. The default store clears them at a close, so a resent PUBLISH after a Clean Session 0 reconnect is dispatched again.
- **The Packet Identifiers.** A new identifier skips every identifier that the store holds, so a kept entry is not given a second exchange.

## Poll and Keep-Alive

Incoming packets are handled by `Poll(timeoutMs)`. The application calls it in a loop:

```text
loop:
	status = client.Poll(timeoutMs)
	if status is not ok: the connection is closed; without the reconnect module, the caller reconnects or stops
	repeat
```

`Poll` waits up to `timeoutMs` on the clock. It handles each packet that arrives: a PUBLISH goes to the handlers, a PINGRESP clears the outstanding PINGREQ, and a SUBACK or UNSUBACK goes to the wait that awaits it. When the time passes with no packet, `Poll` returns `ok`. `Poll(0)` takes what is readable at once and returns, without waiting. A loop that calls `Poll` needs no sleep, because `Poll` waits for the packets itself.

`Poll` returns:

| Status | Meaning |
|--------|---------|
| `ok` | The time passed, or a packet was handled. |
| `noConnection` | The client is not connected and does not reconnect (see [Reconnect](#reconnect)), or the peer closed the connection, or a handler called `Disconnect`. With the reconnect module, the same status is also the wait of an attempt that is not yet due. |
| `busy` | The call is made from a message handler. |
| `timeout` | The keep-alive expired: the PINGRESP was overdue. The connection is closed. |
| `protocolError`, `invalidData`, `outOfRange`, or the transport's error | The packet was refused, and the connection is closed. |

**Keep-alive** (MQTT 3.1.2.10). A Keep Alive of 0 sends no PINGREQ and never closes the connection for inactivity. Otherwise a PINGREQ is sent once the Keep Alive time has passed since the last write. While a PINGREQ is outstanding, no other is sent. A PINGRESP that does not arrive within the Keep Alive time after the PINGREQ closes the connection. The spec says the client SHOULD close the network connection in that case and does not give a time, so the Keep Alive time is used.

**Packets that close the connection.** The client refuses an inbound packet that the server must not send, and closes the connection with `protocolError` (MQTT 3.1.1 section 4.8):

- CONNECT, SUBSCRIBE, UNSUBSCRIBE, PINGREQ and DISCONNECT, which are client-to-server packets.
- A second CONNACK.
- PUBREC, PUBREL and PUBCOMP when the QoS 2 module is off. With the module, a PUBREC or a PUBCOMP that does not answer an entry in the state the spec requires also closes the connection (see [Quality of Service 2](#quality-of-service-2)).
- A PUBACK when the QoS 1 module is off, for an identifier that is not in flight, or for a QoS 2 entry.
- A PUBLISH at QoS 2 when the QoS 2 module is off, and a PUBLISH at QoS 1 when the QoS 1 module is off.
- A SUBACK or UNSUBACK that nothing awaits, or one that does not match the Packet Identifier or the type that is awaited.
- A reserved packet type.

A malformed packet, and a packet larger than `MaxPacketSize`, also close the connection. A PINGRESP with nothing outstanding is accepted, and the connection stays open.

## Handlers

A handler is a `Callback::Function<void(const Message&)>`. It can be a function, a captureless lambda, or a lambda that captures pointers or references. A `Callback::Function` stores its callable in two pointers' worth of bytes (16 bytes on a 64-bit host, 8 on a 32-bit one), and the callable must be trivially copyable. A lambda that holds an object that owns a resource does not compile.

The `Message` fields are `topic`, `payload`, `quality`, `retain` and `duplicate`. Its `topic` and `payload` are views into the receive buffer. They are valid only during the call of the handler. A handler that needs a message later copies its bytes.

While a handler runs, the client is in dispatch:

| Call from a handler | Result |
|---------------------|--------|
| `Publish` | Allowed. The reply is sent while the message is still dispatched. |
| `Disconnect` | Allowed. DISCONNECT is sent and the connection is closed. The dispatch stops, the loop returns `noConnection`, and the remaining packets stay unread in the transport. |
| `SetMessageHandler` | Allowed. |
| `Subscribe`, `Unsubscribe`, `Poll`, `Connect`, `Flush` | `busy`. Nothing is sent, and the connection and the table stay as they were. |

## Reconnect

The reconnect module makes the client connect again after a loss. It is the module of `Reconnect(initialDelayMs, maximumDelayMs)` in the builder. It is off by default: a client without it keeps none of the state below, and it has no connection handler.

```text
Mqtt::ClientBuilder().Transport<T>().Reconnect(1000U, 60000U).Clock<&fn>()
```

**The builder.** `Reconnect` takes the first delay and the largest one, in milliseconds. The defaults are 1000 and 60000. `initialDelayMs` must be at least 1, and `maximumDelayMs` must not be below `initialDelayMs`. Another value fails the build with a `MQTT: ` message.

**What the client keeps.** Each `Connect` by the caller keeps the host pointer, the port and a copy of its `ConnectOptions`, so that the client can connect again with them. The copy holds views, not copies of the strings: the caller keeps the host string, the Client Identifier, the User Name, the Password and the Will alive while the client may reconnect. That is the price of no heap. On a 64-bit host the copy of the `ConnectOptions` is 128 bytes. The module as a whole adds 184 bytes to a client, which holds the copy, the port, the host pointer, the backoff state and the connection handler. The subscriptions add nothing more for it.

**When it reconnects.** A connection that `Connect` made is lost when the peer closes it, when a write or a read fails, when the keep-alive expires, or when a protocol error closes it. A `Disconnect` is not a loss. The first attempt comes `initialDelayMs` after the loss, on the builder's clock. Each failed attempt doubles the delay, up to `maximumDelayMs`, and a successful attempt resets it to `initialDelayMs`. The delays are exact, with no jitter. The builder has no random source, and the attempt times are part of what `Poll` promises.

**What `Poll` returns.** While the client is not connected and the module wants the connection back, `Poll(timeoutMs)` waits for the next attempt. It does not spin. It returns when the attempt falls due or when `timeoutMs` passes, whichever is first:

| Status | Meaning |
|--------|---------|
| `noConnection` | `timeoutMs` passed before the attempt was due. Also the status of a client that does not want the connection back. |
| `ok` | The attempt connected. |
| the attempt's status | The attempt was made and failed, for example `timeout`, or the transport's error. |

When the attempt is due within `timeoutMs`, `Poll` makes it: a blocking `Connect` with the kept options. That attempt can take the kept `timeoutMs` longer than the `Poll` call's own timeout, so the call can run that much longer. While the client waits, the wait is `System::DelayMs`, because there is no transport read to wait in.

**`Disconnect` and `Connect`.** `Disconnect` stops the reconnecting until the caller's next `Connect`. A `Connect` by the caller resets the backoff to `initialDelayMs`. A `Connect` that fails leaves the client disconnected. With the module wanting the connection back, the next attempt then comes `initialDelayMs` later. A `Connect` that fails after its CONNACK does not arm the module.

**Subscriptions after an automatic reconnect.** A loss keeps the subscription table, whatever the Clean Session flag. When the new CONNACK has Session Present 0, the server has no session, and the client sends one SUBSCRIBE for each slot at the quality the slot asked for. Each SUBACK is awaited as `Subscribe` awaits it. A filter that the server refuses with `0x80` frees its slot, and the other filters are still sent. When the server resumed the session (Clean Session 0 and Session Present 1), nothing is sent again, because the server kept the subscriptions (MQTT 3.1.1 section 3.2.2.2). A store that keeps the session resends its QoS 1 and QoS 2 entries on the same rules as a `Connect` by the caller (see [Session Store](#session-store)). A `Connect` by the caller does not resubscribe: with Clean Session 1 it discards the subscriptions, as before, and the caller subscribes again.

**The connection handler.** `SetConnectionHandler` takes a `Callback::Function<void(Mqtt::ConnectionEvent, ResultStatus)>`. It gets three events:

| Event | When | Status |
|-------|------|--------|
| `Connected` | After a `Connect` that the server accepted, by the caller or automatic, once the resubscribe has finished. | The outcome of the connect. |
| `Lost` | When a connection that was up closes, other than by `Disconnect`. | The status of the close. |
| `Attempt` | Before each automatic attempt. | `noConnection` |

If a resubscribe closes the connection, `Lost` comes before the `Connected` that carries the error. The handler has the reentrancy rules of the message handlers. `Publish` and `Disconnect` are allowed, and `Connect`, `Subscribe`, `Unsubscribe`, `Poll` and `Flush` return `busy`.

**Example.** The sensor below connects with a backoff of one second, doubling up to one minute. It subscribes to alarms, and it polls. A `Connected` event records the link state, and a `Connect` that fails is the application's to retry, since the module makes only the attempts after a loss.

```cpp
#include <Adapter/SocketAdapter.h>
#include <Protocols/Network/Mqtt/Client.h>
#include <Protocols/Network/Mqtt/SocketTransport.h>
#include <System/System.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>

// The clock: the low 32 bits of the system's millisecond count, which the client's differences are right across.
uint32 ReconnectNowMs() {
	return static_cast<uint32>(System::GetMs());
}


using ReconnectClient = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder()
		.Transport<Mqtt::SocketTransport<SocketAdapter>>()
		.MaxPacketSize(256U)
		.Subscriptions(4U, 64U)
		.QualityOfService(Mqtt::QualityOfService::AtLeastOnce, 4U)
		.Reconnect(1000U, 60000U)
		.Clock<&ReconnectNowMs>();
}>;


// The host is a view, so it is static: it lives as long as the client may reconnect.
static const char brokerHost[] = "broker.local";
static ResultStatus lastConnectedStatus = ResultStatus::noConnection;


void OnAlarm(const ReconnectClient::Message& message) {
	(void)message;
}


void OnConnection(Mqtt::ConnectionEvent event, ResultStatus status) {
	if (event == Mqtt::ConnectionEvent::Connected) {
		lastConnectedStatus = status;
	}
}


void RunSensor(ReconnectClient& client) {
	ReconnectClient::ConnectOptions options;
	options.clientIdentifier = "sensor-7";
	options.cleanSession = false;
	client.SetConnectionHandler(&OnConnection);
	if (client.Connect(brokerHost, 1883U, options) != ResultStatus::ok) {
		return;
	}

	client.Subscribe("alarms/#", &OnAlarm, Mqtt::QualityOfService::AtLeastOnce, 1000U);
	while (true) {
		// While the link is down, Poll waits for the next attempt, and makes it when it is due.
		(void)client.Poll(1000U);
	}
}
```

## Version 5.0

`Version5()` makes the client an MQTT 5.0 client. The choice is made at compile time: a client built without it is the MQTT 3.1.1 client of the sections above, and it holds none of the 5.0 code or data. The 5.0 client sends the 5.0 packets, reads the 5.0 packets of the server, and keeps the limits of the server. The calls are the same, with the additions in this section.

| Call | Default | Sets |
|------|---------|------|
| `.Version5()` | MQTT 3.1.1 | The protocol level 5, and the 5.0 packets for every packet that the client sends and reads (MQTT 5.0 section 3.1). |
| `.AssignedIdentifierLength(bytes)` | 64 | The buffer of the Client Identifier that the server assigns (section 3.2.2.3.7), from 1 to 65535 bytes. It has no effect on a 3.1.1 client. |
| `.TopicAliases(inbound, outbound, maxTopicLength)` | off | The topic aliases of section 3.3.2.3.4, with `inbound` aliases that the server may send and `outbound` that the client sends, each entry up to `maxTopicLength` bytes (default 64). See [Topic Aliases](#topic-aliases). |

### Connect and Will Properties

The properties of CONNECT are in `ConnectOptions::properties`, which exists only in a 5.0 client. The Clean Start flag is `cleanSession`.

| Field | Default | Sends |
|-------|---------|-------|
| `properties.sessionExpiryIntervalSeconds` | 0 | The Session Expiry Interval (see [Session expiry](#session-expiry)). A value of 0 is not sent, since it is the default. |
| `properties.requestProblemInformation` | `true` | The Request Problem Information. `false` is sent; `true` is the default and is not sent. |
| `properties.requestResponseInformation` | `false` | The Request Response Information. `true` is sent. |
| `properties.userProperties` | empty | The user properties of CONNECT, as a span of name and value pairs. |

The Receive Maximum is the size of the inbound QoS 2 table, or the outbound in-flight count when the client builds QoS 1 without QoS 2. It is not sent when QoS is not built. The Maximum Packet Size is the client's `MaxPacketSize`. The Topic Alias Maximum is sent as the `inbound` count of `TopicAliases()`, and it is omitted when that count is 0 or the module is off.

The Will of a 5.0 client has the properties of section 3.1.3.2 in its `properties` member: `willDelayInterval`, `payloadFormatIndicator`, `messageExpiryInterval`, `contentType`, `responseTopic`, `correlationData`, and `userPropertyPairs`. The optional ones are left out when they are not set.

### Server Limits

`GetServerLimits()` returns the limits that the server gave in its CONNACK, as a `ServerLimits`. Each limit that the server does not give has the default of the specification:

| Field | Default | Enforced by the client |
|-------|---------|------------------------|
| `receiveMaximum` | 65535 | The outbound QoS 1 and QoS 2 entries in flight. A PUBLISH past it returns `filled`. |
| `maximumQualityOfService` | `ExactlyOnce` | A PUBLISH above it returns `notSupported` and is not sent (MQTT-3.2.2-11). |
| `retainAvailable` | `true` | A PUBLISH with retain returns `notSupported` when it is `false` (MQTT-3.2.2-14). |
| `maximumPacketSize` | none | A packet larger than it returns `bufferOverflow` and is not sent (MQTT-3.2.2-15). |
| `topicAliasMaximum` | 0 | The usable outbound aliases are the smaller of `outbound` and this value. 0 means the client sends no aliases (see [Topic Aliases](#topic-aliases)). |
| `wildcardSubscriptionAvailable` | `true` | A SUBSCRIBE with a wildcard returns `notSupported` and is not sent. |
| `sharedSubscriptionAvailable` | `true` | A SUBSCRIBE of a shared subscription returns `notSupported` and is not sent. |
| `subscriptionIdentifiersAvailable` | `true` | A SUBSCRIBE with a Subscription Identifier returns `notSupported` and is not sent (MQTT 5.0 section 3.2.2.3.12). |
| `serverKeepAliveSeconds` | none | Replaces the Keep Alive of the connection (MQTT-3.2.2-21). |

`GetServerLimits()` exists only in a 5.0 client. A 3.1.1 client has no server limits, and the call does not compile.

The server's Assigned Client Identifier is copied into the buffer of `AssignedIdentifierLength()`. The reconnect module and the session identity use it, so a reconnect with the same server finds its session. An identifier longer than the buffer fails the Connect with a DISCONNECT of 0x80 and `bufferOverflow`.

### Reason Codes

`GetLastReasonCode()` returns the Reason Code of the last packet that carried one: the CONNACK, a server DISCONNECT, a SUBACK, an UNSUBACK, a PUBACK, a PUBREC or a PUBCOMP. It exists only in a 5.0 client, and it starts at `Success`.

A CONNACK with a Reason Code of 0x80 or above refuses the connection. The Connect returns the status of the code, the transport closes, and the Reason Code is kept:

| Reason Code | Status |
|-------------|--------|
| 0x86 Bad User Name or Password, 0x8C Bad Authentication Method | `authenticationFailed` |
| 0x87 Not authorized, 0x8A Banned | `authorizationFailed` |
| 0x84 Unsupported Protocol Version, 0x9A, 0x9B, 0x9E, 0xA1, 0xA2 | `notSupported` |
| 0x85 Client Identifier not valid, 0x8F, 0x90, 0x94 | `invalidParameter` |
| 0x81 Malformed Packet, 0x99 Payload Format Invalid | `invalidData` |
| 0x82 Protocol Error, 0x93 Receive Maximum exceeded | `protocolError` |
| 0x95 Packet too large | `bufferOverflow` |
| 0x80, 0x83, 0x88, 0x89, 0x8B, 0x8D, 0x8E, 0x96, 0x97, 0x98, 0x9C, 0x9D, 0x9F, 0xA0 | `serviceUnavailable` |
| Any other code | `protocolError` |

The other packets follow the specification:

- A SUBACK code of 0x80 or above is a refusal: `Subscribe` returns `nack`, and the code is in `GetLastReasonCode()`.
- An UNSUBACK code below 0x80 (0x00, or 0x11 when there was no subscription) removes the subscription, and `Unsubscribe` returns `ok`. A code of 0x80 or above keeps it, and `Unsubscribe` returns `nack` with the code in `GetLastReasonCode()`. See [Unsubscribe](#unsubscribe).
- A PUBACK, a PUBCOMP, or a PUBREC with a code of 0x80 or above ends the message: the delivery handler gets `nack` for it. A PUBREC with such a code ends the QoS 2 exchange at once, and no PUBREL is sent (MQTT 5.0 section 4.3.3).
- A QoS 2 PUBLISH from the server past the client's Receive Maximum is answered with a DISCONNECT of 0x93, and the connection closes. A packet from the server larger than the client's `MaxPacketSize` is answered with a DISCONNECT of 0x95, and the connection closes.
- A packet that is malformed, or a protocol error, is answered with a DISCONNECT of 0x81 or 0x82, and the connection closes (MQTT 5.0 section 4.13).

### Disconnect

`Disconnect()` sends the short form of DISCONNECT, with Normal disconnection. `Disconnect(Version5::ReasonCode)` sends the code given, and accepts only the codes that the client may send (MQTT 5.0 section 3.14.2.1): 0x00, 0x04, 0x80, 0x81, 0x82, 0x83, 0x90, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98 and 0x99. Any other code returns `invalidParameter`, and the connection stays open.

A DISCONNECT from the server closes the connection. Its Reason Code is kept in `GetLastReasonCode()`, the client sends nothing back, and the reconnect module sees a loss, as it does for any other close.

### Session Expiry

The Session Expiry Interval decides whether the session is kept after the connection closes. With 0, which is the default, the session ends with the connection: the QoS entries that are in flight are discarded, and a later Connect starts a new session (MQTT 5.0 section 3.1.2.11.2, MQTT-3.1.2-23, and section 4.1, MQTT-4.1.0-1 and MQTT-4.1.0-2). With a value above 0, the session is kept, as a Clean Session 0 session is in MQTT 3.1.1.

The Session Expiry Interval that the server gives in its CONNACK is not read. The client keeps the value it sent.

### Publish Properties

`PublishOptions::properties` holds the properties of a PUBLISH (MQTT 5.0 section 3.3.2.3). It exists only in a 5.0 client, and `Publish` with a payload and a quality, without options, sends none of them.

| Field | Sends | Refused, before anything is sent |
|-------|-------|----------------------------------|
| `payloadFormatIndicator` | Payload Format Indicator, 0 or 1 (section 3.3.2.3.2) | A value above 1, with `invalidParameter` |
| `messageExpiryIntervalSeconds` | Message Expiry Interval (section 3.3.2.3.3) | Never |
| `contentType` | Content Type (section 3.3.2.3.9) | A string that is not valid UTF-8, with `invalidParameter` |
| `responseTopic` | Response Topic (section 3.3.2.3.5) | A string that is not a valid topic name, or has a wildcard (MQTT-3.3.2-14), with `invalidParameter` |
| `correlationData` | Correlation Data (section 3.3.2.3.6) | More than 65535 bytes, with `outOfRange` |
| `userProperties` | User Property pairs, in their order (section 3.3.2.3.7) | A pair that is not valid UTF-8, with `invalidParameter` |

The server's Maximum QoS and Retain Available are checked first, as before, and the properties are checked before the packet identifier is taken. A refused PUBLISH sends and stores nothing, and the next packet identifier is the same as before. The client sends no Subscription Identifier, since a PUBLISH of a client must not carry one (MQTT-3.3.4-6). It sends a Topic Alias only when `TopicAliases()` gives it outbound aliases (see [Topic Aliases](#topic-aliases)).

A PUBLISH at QoS 0, 1 or 2 is written head first and then its payload, as it is in MQTT 3.1.1. Only the head (the fixed header, the topic, the packet identifier and the property block) must fit in `MaxPacketSize`, so the payload may be larger than the buffer. The whole packet must fit in the server's Maximum Packet Size, and a PUBLISH that does not returns `bufferOverflow` before anything is sent.

### Message Properties

`Message::properties` exists only in a 5.0 client. It holds the properties of a PUBLISH that the server sent (section 3.3.2.3), as the views of the receive buffer. The fields are `payloadFormatIndicator`, `messageExpiryIntervalSeconds`, `contentType`, `responseTopic` and `correlationData`, each an optional that is set when the server sent it. The `userProperties` are a view: `GetCursor()` returns the entries in the order that the server sent them, and a loop reads each pair with `AsStringPair()`. The `subscriptionIdentifiers` are a list for a range-based loop, one value for each Subscription Identifier of the PUBLISH, in the order that the server sent them. A server sends one identifier for each of the subscriptions that matched the message.

The views are valid only during the call of the handler, as the rest of the message is.

A PUBLISH whose properties do not decode is a Malformed Packet: the client sends a DISCONNECT of 0x81 and closes. A property given twice where the specification allows it once, such as the Payload Format Indicator, is a Protocol Error: the DISCONNECT is 0x82 (MQTT 5.0 section 4.13). In both cases the handler does not run.

### Subscribe Options

`Subscribe(filter, handler, quality, options)` takes a `SubscribeOptions`, which exists only in a 5.0 client:

| Field | Default | Sets (MQTT 5.0 section 3.8.3.1 and 3.8.2.1) |
|-------|---------|---------------------------------------------|
| `noLocal` | `false` | No Local: the server does not send the client's own PUBLISH on the subscription. Refused on a shared subscription (MQTT-3.8.3-4). |
| `retainAsPublished` | `false` | Retain As Published. |
| `retainHandling` | `SendAtSubscribe` | Retain Handling: `SendAtSubscribe`, `SendIfNewSubscription` or `DoNotSend`. |
| `subscriptionIdentifier` | none | The Subscription Identifier, from 1 to 268,435,455. The server returns it in each PUBLISH of the subscription. |
| `userProperties` | empty | The user properties of the SUBSCRIBE, as name and value pairs, in their order. |

The options are refused before anything is sent: with `invalidParameter` for a Subscription Identifier of 0 or above 268,435,455, a Retain Handling above 2, No Local on a shared subscription, or a user property that is not valid UTF-8. A Subscription Identifier that the server does not take, when its CONNACK gave Subscription Identifiers Available 0, returns `notSupported`. A refused SUBSCRIBE takes no packet identifier.

The options are kept with the subscription, so [Reconnect](#reconnect) sends them again when the server has no session. The `Subscribe` that takes a quality and a timeout, without options, sends no options and keeps none.

### Resend with Properties

A QoS 1 or QoS 2 PUBLISH with properties is kept in the session store with the properties: the stored entry is the property block (its Property Length, then the properties) followed by the payload, as the packet has them. A resend after a reconnect writes the same packet again, with the DUP flag set, the same packet identifier and the same properties, in the order of the store (MQTT 5.0 section 4.4, MQTT-4.4.0-1 and MQTT-4.4.0-2).

| Store | Resends the PUBLISH with its properties |
|-------|-----------------------------------------|
| `ConnectionSessionStore` (the default) | No. It keeps no copy of the message, as in MQTT 3.1.1. |
| `MemorySessionStore<OutboundCount, InboundCount, MaxTopicLength, MaxPayloadBytes>` | Yes. `MaxPayloadBytes` bounds the property block and the payload together. |
| `EbdbSessionStore` | Yes. The record keeps the property block before the payload, and a reboot resend is tested. |

A resend writes the head again from the stored property block, then the stored payload, as the first send does. A store that a 5.0 client uses has `AddOutboundWithProperties(entry, block)` as well as `AddOutbound` (ClientSessionStore.h): the built-in stores have both, and the 3.1.1 path calls only `AddOutbound`.

### Unsubscribe

`Unsubscribe(filter)` sends an UNSUBSCRIBE and waits for the UNSUBACK. The UNSUBACK code (MQTT 5.0 section 3.11.3) decides the result:

- A code below 0x80 (0x00 Success, or 0x11 No subscription existed) removes the subscription. `Unsubscribe` returns `ok`.
- A code of 0x80 or above (0x80 Unspecified error, and the other failure codes) keeps the subscription, since the server may still hold it. `Unsubscribe` returns `nack`, and `GetLastReasonCode()` returns the code. A later `Subscribe` to the same filter uses the same slot.

An UNSUBACK whose number of codes does not match the filter is a Protocol Error, and the connection closes.

### Topic Aliases

A topic alias is a 2-byte number that stands for a topic name in the connection, so a PUBLISH can send the alias with an empty topic (MQTT 5.0 section 3.3.2.3.4). `TopicAliases(inbound, outbound, maxTopicLength)` builds the alias tables. It is off by default, and a client built without it keeps no table and sends no alias.

- `inbound` is the number of aliases that the server may send. It is the Topic Alias Maximum of the CONNECT. A value of 0 leaves the property out.
- `outbound` is the number of aliases that the client may send. The client uses `min(outbound, the server's Topic Alias Maximum)`, and a server that sends no maximum, or 0, gets no aliases.
- `maxTopicLength` is the longest topic that an alias can hold, in bytes, from 1 to 65535. Each table entry keeps that many bytes, and the tables take RAM in proportion to `inbound + outbound` and `maxTopicLength`. The size rows in the README give the measured cost.

`TopicAliases()` needs at least one of the two counts above 0, and it needs `Version5()`. Otherwise the client does not compile, with a message that names the call.

The tables are cleared on each connection (MQTT-3.3.2-7), so an alias of one connection is unknown on the next.

**Inbound.** A PUBLISH with a topic and an alias sets the alias to that topic, and the handler's `Message::topic` is the topic. A PUBLISH with an empty topic and a known alias is delivered with the topic of the alias. The client refuses the following:

| Case | Action |
|------|--------|
| An alias of 0, or an alias above the `inbound` count | DISCONNECT 0x94 (Topic Alias invalid), and the connection closes. The Connect or Poll returns `invalidParameter`. |
| An empty topic with an alias that has no topic yet | DISCONNECT 0x82 (Protocol Error), and the connection closes (section 3.3.4). The Poll returns `protocolError`. |
| A topic longer than `maxTopicLength` with an alias | DISCONNECT 0x97 (Quota exceeded), and the connection closes. The Poll returns `outOfRange`. The topic does not fit the entry, and the client does not keep part of it. |

The client sends 0x97 for the last case, as the reason-code table of section 2.4 defines it: "An implementation or administrative imposed limit has been exceeded", which the table lists for the "Client or Server". It is not 0x95, since the table defines 0x95 as a packet larger than the Maximum Packet Size, and this is a topic longer than the table's entries, a limit of the client. It is not 0x82, which is for a packet that breaks the protocol.

A client built without `TopicAliases()` sends no Topic Alias Maximum, so any Topic Alias from the server is a Protocol Error: the client answers DISCONNECT 0x94 (section 3.3.4, rule 1), and it closes, even for an alias of 0.

**Outbound.** The automatic policy chooses the alias of each PUBLISH:

1. A topic that is in the table is sent with its alias and an empty topic, and the entry is used again, so it is the most recently used.
2. A topic that is not in the table takes a free alias, and the topic and the alias go out together. The PUBLISH defines the alias.
3. When the table is full, the least recently used alias is redefined with the new topic (section 3.3.2.3.4 allows the redefinition).
4. A topic that is empty, or longer than `maxTopicLength`, is sent in full with no alias, and it takes no entry.

The client has no per-PUBLISH override: every PUBLISH of a topic in the table is sent with its alias, so a caller that needs the full topic on one PUBLISH uses a client built without `TopicAliases()`.

**Resend.** A QoS 1 or QoS 2 PUBLISH that a reconnect resends is sent with the full topic and no alias, since the alias table is empty on the new connection. The first PUBLISH of a topic after the reconnect defines the alias again.

A PUBLISH whose head does not fit the server's Maximum Packet Size returns `bufferOverflow` and is not sent, even when the other form (with or without the alias) would fit, since a resend is stored with the full topic.

```cpp
#include <Adapter/SocketAdapter.h>
#include <Protocols/Network/Mqtt/Client.h>
#include <Protocols/Network/Mqtt/SocketTransport.h>
#include <System/System.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <span>


// The clock of the client, in milliseconds: the low 32 bits of the system's count.
inline uint32 AliasNowMs() {
	return static_cast<uint32>(System::GetMs());
}


using AliasClient = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder()
		.Version5()
		.Transport<Mqtt::SocketTransport<>>()
		.TopicAliases(4U, 8U, 32U)
		.Clock<&AliasNowMs>();
}>;


// The first PUBLISH sends the topic with its alias, and the second sends the alias with an empty topic.
inline ResultStatus PublishReadingTwice(AliasClient& client) {
	const std::array<uint8, 2> reading{ 0x32U, 0x31U };
	ResultStatus status = client.Publish("sensor/kitchen/temp", std::span<const uint8>(reading));
	if (status != ResultStatus::ok) {
		return status;
	}

	return client.Publish("sensor/kitchen/temp", std::span<const uint8>(reading));
}
```

### Version 5.0 Example

The example connects with a session that lasts an hour, lets the server assign the identifier, reads the server's limits, and publishes at the highest quality that the server allows.

```cpp
#include <Adapter/SocketAdapter.h>
#include <Protocols/Network/Mqtt/Client.h>
#include <Protocols/Network/Mqtt/SocketTransport.h>
#include <System/System.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <span>


// The clock of the client, in milliseconds: the low 32 bits of the system's count.
inline uint32 Version5NowMs() {
	return static_cast<uint32>(System::GetMs());
}


using Client5 = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder()
		.Version5()
		.Transport<Mqtt::SocketTransport<>>()
		.QualityOfService(Mqtt::QualityOfService::AtLeastOnce, 4U)
		.AssignedIdentifierLength(32U)
		.Clock<&Version5NowMs>();
}>;


ResultStatus RunSensorVersion5(SocketAdapter& adapter) {
	Mqtt::SocketTransport<> transport(adapter);
	Client5 client(transport);

	// The user property is held by the array, which lives as long as the Connect call.
	std::array<Client5::UserProperty, 1> userProperties{ Client5::UserProperty{ "device", "kitchen" } };
	Client5::ConnectOptions options;
	options.clientIdentifier = "";
	options.cleanSession = false;
	options.properties.sessionExpiryIntervalSeconds = 3600U;
	options.properties.userProperties = std::span<const Client5::UserProperty>(userProperties);
	ResultStatus status = client.Connect("broker.example", 1883U, options);
	if (status != ResultStatus::ok) {
		return status;
	}

	// The server's Maximum QoS caps the publish: a QoS above it returns notSupported, so the client asks for the highest one that is allowed.
	const Client5::ServerLimits& limits = client.GetServerLimits();
	Client5::PublishOptions publishOptions;
	publishOptions.quality = Mqtt::QualityOfService::AtMostOnce;
	if (static_cast<uint8>(limits.maximumQualityOfService) >= 1U) {
		publishOptions.quality = Mqtt::QualityOfService::AtLeastOnce;
	}

	const std::array<uint8, 2> reading{ 0x32U, 0x31U };
	Result<uint16> published = client.Publish("sensor/kitchen/temp", std::span<const uint8>(reading), publishOptions);
	if (published.IsErr()) {
		return published.Error();
	}

	// The loop returns when the connection closes. After a server DISCONNECT, GetLastReasonCode() says why.
	while (true) {
		status = client.Poll(1000U);
		if (status != ResultStatus::ok) {
			return status;
		}
	}
}
```

### Request and Response

MQTT 5.0 section 4.10 describes a request and its response with two properties of the PUBLISH: the requester sends its request with a Response Topic, and the responder publishes the answer to that topic, with the Correlation Data of the request. The client has no helper for it. The requester subscribes to its Response Topic, publishes the request with the Response Topic and a Correlation Data that names the request, and reads the answer in the handler by its Correlation Data. The example waits for one answer.

```cpp
#include <Adapter/SocketAdapter.h>
#include <Protocols/Network/Mqtt/Client.h>
#include <Protocols/Network/Mqtt/SocketTransport.h>
#include <System/System.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <array>
#include <span>


// The clock of the client, in milliseconds: the low 32 bits of the system's count.
inline uint32 RequestNowMs() {
	return static_cast<uint32>(System::GetMs());
}


using RequestClient = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder()
		.Version5()
		.Transport<Mqtt::SocketTransport<>>()
		.QualityOfService(Mqtt::QualityOfService::AtLeastOnce, 4U)
		.Subscriptions(4U, 64U)
		.Clock<&RequestNowMs>();
}>;


// The identifier of this request, which the answer carries back as its Correlation Data.
static const std::array<uint8, 1> requestIdentifier{ 0x41U };
static bool answerReceived = false;


// The handler of the Response Topic. The answer is kept when its Correlation Data is the identifier of this request.
static void OnAnswer(const RequestClient::Message& message) {
	if (!message.properties.correlationData.has_value()) {
		return;
	}

	std::span<const uint8> correlation = *message.properties.correlationData;
	if (std::equal(correlation.begin(), correlation.end(), requestIdentifier.begin(), requestIdentifier.end())) {
		answerReceived = true;
	}
}


ResultStatus RunRequestVersion5(SocketAdapter& adapter) {
	Mqtt::SocketTransport<> transport(adapter);
	RequestClient client(transport);

	RequestClient::ConnectOptions options;
	options.clientIdentifier = "requester";
	ResultStatus status = client.Connect("broker.example", 1883U, options);
	if (status != ResultStatus::ok) {
		return status;
	}

	// The subscription is made before the request is sent, so the answer cannot arrive before it.
	status = client.Subscribe("reply/requester", &OnAnswer, Mqtt::QualityOfService::AtLeastOnce);
	if (status != ResultStatus::ok) {
		return status;
	}

	// The request goes to the service's topic. Its Response Topic is the topic the answer is subscribed to.
	const std::array<uint8, 2> request{ 0x72U, 0x71U };
	RequestClient::PublishOptions publishOptions;
	publishOptions.quality = Mqtt::QualityOfService::AtLeastOnce;
	publishOptions.properties.responseTopic = "reply/requester";
	publishOptions.properties.correlationData = std::span<const uint8>(requestIdentifier);
	Result<uint16> published = client.Publish("service/status", std::span<const uint8>(request), publishOptions);
	if (published.IsErr()) {
		return published.Error();
	}

	// Poll until the answer has come, or the connection closes.
	while (!answerReceived) {
		status = client.Poll(1000U);
		if (status != ResultStatus::ok) {
			return status;
		}
	}

	return ResultStatus::ok;
}
```

## A Complete Example

The example connects over TCP to a broker, subscribes with a lambda handler, publishes one reading, and runs a `Poll` loop. The adapter is the port's socket adapter, and the application sets its parameters before the call. The clock is a function the application writes. It reads the system's millisecond count, which is the same clock the WebSocket page uses with `System::GetMs()`. The count is 64-bit, so the function takes its low 32 bits, and the client's differences are wrap-safe.

```cpp
#include <Adapter/SocketAdapter.h>
#include <Protocols/Network/Mqtt/Client.h>
#include <Protocols/Network/Mqtt/SocketTransport.h>
#include <System/System.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <span>


// The clock of the client, in milliseconds. System::GetMs() counts 64 bits, and the client takes the low 32. The low 32 bits wrap about
// every 49 days, and the client's differences are wrap-safe.
inline uint32 MonotonicMs() {
	return static_cast<uint32>(System::GetMs());
}


// The application's handling of a setpoint. Its definition belongs to the application.
void ApplySetpoint(uint8 value);


using Client = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder()
		.Transport<Mqtt::SocketTransport<>>()
		.Subscriptions(2U, 32U)
		.Clock<&MonotonicMs>();
}>;


// Connects, subscribes, publishes one reading, and polls until the connection closes. The caller reconnects after an error.
ResultStatus RunSensorClient(SocketAdapter& adapter) {
	Mqtt::SocketTransport<> transport(adapter);
	Client client(transport);

	Client::ConnectOptions options;
	options.clientIdentifier = "sensor-kitchen";
	options.keepAliveSeconds = 30U;
	ResultStatus status = client.Connect("broker.example", 1883U, options);
	if (status != ResultStatus::ok) {
		return status;
	}

	// The handler captures nothing. Its message views are valid only during the call.
	status = client.Subscribe("sensor/kitchen/#", [](const Client::Message& message) {
		if (message.topic == "sensor/kitchen/setpoint" && !message.payload.empty()) {
			ApplySetpoint(message.payload[0]);
		}
	});
	if (status != ResultStatus::ok) {
		return status;
	}

	const std::array<uint8, 2> reading{ 0x32U, 0x31U };
	status = client.Publish("sensor/kitchen/temp", std::span<const uint8>(reading));
	if (status != ResultStatus::ok) {
		return status;
	}

	// Poll waits up to 1000 ms per call, so the loop needs no sleep. It returns when the connection closes.
	while (true) {
		status = client.Poll(1000U);
		if (status != ResultStatus::ok) {
			return status;
		}
	}
}
```

Code that the library ships and that must run with or without an RTOS sleeps with `System::DelayMs`. RTOS-only code sleeps with `OS::Rtos::Sleep`, and never with `vTaskDelay`. The example needs no sleep, because `Poll` does the waiting.

## What Comes Next

The client core is the first part of issue #162. These are the later modules, in the order of the issue's stages. Each one is added through a builder method, and a module that is not chosen is not built:

- The parts of MQTT 5.0 that the client does not build yet: topic aliases, subscription identifiers, and the enhanced authentication of AUTH (see [Version 5.0](#version-50)).

The EBDB store, which keeps the session across a reboot, is part of [Session Store](#session-store). `MemorySessionStore` keeps the session only while the client lives.
