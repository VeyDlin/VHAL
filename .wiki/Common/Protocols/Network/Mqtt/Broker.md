# Broker

The MQTT 3.1.1 broker of VHAL. It accepts client connections, runs their CONNECT handshake, takes their subscriptions, and routes their PUBLISH messages to the clients whose subscriptions match. It runs on one task, uses no heap, and has a fixed pool of clients and subscriptions. The broker is built from a `BrokerBuilder` chain, as the client is built from a `ClientBuilder` chain.

Header: `#include <Protocols/Network/Mqtt/Broker.h>`, with `BrokerBuilder.h` for the builder and `BrokerSubscriptions.h` for the subscription pool. The listener comes from `SocketListener.h`, and the packets from the headers of [Packets](Packets.md).

## Table of Contents

- [What It Is](#what-it-is)
- [Building a Broker](#building-a-broker)
- [Poll](#poll)
- [Connections](#connections)
- [Subscriptions](#subscriptions)
- [Routing](#routing)
- [Quality of Service](#quality-of-service)
- [Retained Messages](#retained-messages)
- [Will Messages](#will-messages)
- [Authentication and Authorization](#authentication-and-authorization)
- [Sessions](#sessions)
- [The Application Side](#the-application-side)
- [Statistics](#statistics)
- [A Complete Example](#a-complete-example)
- [What Comes Next](#what-comes-next)

## What It Is

The broker implements the server side of the MQTT 3.1.1 core:

- CONNECT and CONNACK, with assigned Client Identifiers, takeover of a duplicate identifier, and refusals.
- The keep-alive, with PINGREQ and PINGRESP, and DISCONNECT.
- SUBSCRIBE and UNSUBSCRIBE, with the `+` and `#` filters.
- PUBLISH from clients at QoS 0, QoS 1 and QoS 2, routed to subscribers at QoS 0, or at QoS 1 when the builder has `QualityOfService(AtLeastOnce)`, or at QoS 2 when it has `QualityOfService(ExactlyOnce)`.

It has no task of its own. The application calls `Poll` from one task, and the broker is not thread-safe. Time comes from the clock that the builder names, so the broker runs with or without an RTOS.

Nothing is allocated. Each client slot holds a connection and a receive buffer of `MaxPacketSize` bytes, one send buffer of the same size is shared by all slots, and the subscriptions are an array sized by `Subscriptions()`. No exception is thrown.

Will messages are built when the builder has `Will()`, as [Will Messages](#will-messages) describes, and retained messages when it has a store, as [Retained Messages](#retained-messages) describes. QoS 1 and QoS 2 to subscribers are built with `QualityOfService()`, as [Quality of Service](#quality-of-service) describes. Session state is not built yet. [What Comes Next](#what-comes-next) lists the rest.

## Building a Broker

The broker is a template over a constant expression that returns the builder. The listener and the clock are required, and each other option has a default:

```cpp
#include <Protocols/Network/Mqtt/Broker.h>
#include <Protocols/Network/Mqtt/BrokerBuilder.h>
#include <Protocols/Network/Mqtt/SocketListener.h>
#include <System/System.h>
#include <Utilities/DataTypes.h>


inline uint32 MonotonicMs() {
	return static_cast<uint32>(System::GetMs());
}


using Broker = Mqtt::Broker<+[] {
	return Mqtt::BrokerBuilder()
		.Listener<Mqtt::SocketListener<>>()
		.Clock<&MonotonicMs>()
		.MaxClients(4U)
		.MaxPacketSize(256U)
		.WriteTimeout(1000U)
		.ConnectTimeout(10000U)
		.IdleWait(10U)
		.Subscriptions(16U, 64U);
}>;
```

| Call | Default | Sets |
|------|---------|------|
| `.Listener<T>()` | None: required | The listener class. `T` must satisfy `Mqtt::Listener` (see [Transports](Transports.md)). `SocketListener<>` is the socket wrapper. |
| `.Clock<&Fn>()` | None: required | The function that returns the time in milliseconds as `uint32`. The broker takes wrap-safe differences of its values. |
| `.MaxClients(count)` | 4 | The number of clients served at once. Each one takes a slot. At least 1. |
| `.MaxPacketSize(bytes)` | 256 | The size of the receive buffer of each slot, and of the shared send buffer. A packet larger than the receive buffer is refused. It holds the whole packet, with its fixed header. |
| `.WriteTimeout(ms)` | 1000 | The time that one write to a client may take. A write that fails or times out closes that client. |
| `.ConnectTimeout(ms)` | 10000 | The time a new connection has to send its CONNECT. |
| `.MaxClientIdentifierLength(bytes)` | 23 | The longest Client Identifier that the broker accepts. The slot stores it, so the size is fixed at compile time. |
| `.IdleWait(ms)` | 10 | The longest wait of an idle pass of `Poll`. 0 makes an idle pass return at once. |
| `.Subscriptions(count, maxFilterLength, perClient)` | `count` 16, `maxFilterLength` 64, `perClient` 0 | The subscriptions of all the clients together: `count` entries, each with room for a Topic Filter of `maxFilterLength` bytes. `perClient` is the most entries that one client may hold, and 0 is no cap. [The per-client cap](#subscriptions) describes it. |
| `.GuaranteeRestore()` | None: the check is off | Checks at the build that a cap is set and that `MaxClients` times `perClient` is not above `count`, so that a SUBSCRIBE and a restore within the cap never fail for a full pool. [The per-client cap](#subscriptions) describes it. |
| `.Retained<Store>()` | None: the module is off | The store of the retained messages. `Store` must satisfy `Mqtt::RetainedStore`, and [Retained Messages](#retained-messages) describes it. |
| `.Will(maxTopicLength, maxPayloadBytes)` | None: the module is off | Each slot keeps one will, with a topic of up to `maxTopicLength` bytes and a payload of up to `maxPayloadBytes` bytes. The defaults are 64 and 128. [Will Messages](#will-messages) describes it. |
| `.QualityOfService(highest, inFlightPerClient)` | `AtMostOnce`, 4 | The highest QoS that is granted and sent at. `AtLeastOnce` builds the QoS 1 module, and `inFlightPerClient` is the window of messages in flight to each client, from 1 to 65535. `ExactlyOnce` builds the QoS 2 module too. [Quality of Service](#quality-of-service) describes it. |

The options are read at compile time, so the sizes of the broker are constants of its type. A builder method that is not called leaves its default.

`Subscriptions(0)` gives an empty pool. The pool is then an empty class with no members, and the broker holds it as a `[[no_unique_address]]` member, so it takes no RAM for subscriptions. Every SUBSCRIBE filter is refused with 0x80, and no message matches. `BrokerSubscriptions.h` holds the pool, and `TestBrokerRoute.cpp` checks that an empty pool is an empty class.

A mistake in the chain fails the build. Each message begins with `MQTT: `:

| Mistake | Message |
|---------|---------|
| No `.Listener<T>()` | `MQTT: Listener<T>() is missing: give the listener class, for example .Listener<Mqtt::SocketListener<>>()` |
| A `T` that is not a listener | `MQTT: Listener<T>() needs a type that satisfies Mqtt::Listener: ConnectionType, Accept(timeoutMs) and Close() with the signatures of Listener.h` |
| No `.Clock<&fn>()` | `MQTT: Clock<&fn>() is missing: the broker reads its time from it, for example .Clock<&NowMs>()` |
| `.MaxClients(0)` | `MQTT: MaxClients() is below 1: a broker serves at least one client` |
| `.MaxPacketSize(bytes)` below the smallest CONNECT packet | `MQTT: MaxPacketSize() is below the smallest CONNECT packet, which is 14 bytes` |
| `.MaxClientIdentifierLength(bytes)` below 23 | `MQTT: MaxClientIdentifierLength() is below 23, the shortest Client Identifier that a server MUST allow (MQTT 3.1.1 section 3.1.3.1)` |
| `.Subscriptions()` with a filter length outside 1 to 65535 | `MQTT: Subscriptions() needs a maxFilterLength from 1 to 65535 bytes, the longest UTF-8 string of the protocol` |
| `.Subscriptions(count, maxFilterLength, perClient)` with `perClient` above `count` | `MQTT: Subscriptions() needs a perClient that is not above count, the size of the pool` |
| `.GuaranteeRestore()` with no cap, that is `perClient` of 0 | `MQTT: GuaranteeRestore() needs a per-client cap: Subscriptions(count, maxFilterLength, perClient) with perClient above 0` |
| `.GuaranteeRestore()` with `MaxClients` times `perClient` above `count` | `MQTT: GuaranteeRestore() is refused: maxClients times perClient is above the pool count, so a restore may not fit (MaxClients, Subscriptions)` |
| `.Retained<T>()` with a `T` that is not a store | `MQTT: Retained<T>() needs a type that satisfies Mqtt::RetainedStore: Store, GetCount, Get and Clear with the signatures of RetainedStore.h` |
| `.Will(0)` for the topic length | `MQTT: Will() needs a maxTopicLength of at least 1 byte, since a Topic Name has at least one character (MQTT-4.7.3-1)` |
| `.QualityOfService(static_cast<Mqtt::QualityOfService>(3))`, a QoS above 2 | `MQTT: QualityOfService() needs a QoS of 0, 1 or 2` |
| `.QualityOfService()` with an `inFlightPerClient` of 0, or above 65535 | `MQTT: QualityOfService() needs an inFlightPerClient from 1 to 65535 messages` |
| `.Authorizer<Mqtt::TopicPrefixAuthorizer>()` with no `.Authenticator<T>()` | `MQTT: Authorizer<TopicPrefixAuthorizer>() needs an authenticator that binds the Client Identifier, such as Authenticator<StaticCredentials<...>>(), since the prefix is the identifier the client chose (BrokerAuthentication.h)` |

The broker does not close its connections in its destructor. Call `Close()` first (see [Poll](#poll)).

## Poll

The application drives the broker by calling `Poll(timeoutMs)` in a loop. `Poll` runs passes until `timeoutMs` has passed on the clock. Each pass does this, in order:

1. **Accept.** When a slot is free, the listener's `Accept` is called once. A connection that arrives takes the free slot, in the state "waiting for CONNECT", and its accept time is kept. With every slot taken, `Accept` is not called.
2. **Receive.** Each occupied slot is read once, with a timeout of 0. A complete packet is handled, and then released. With no free slot, the first occupied slot's read takes the idle wait instead, so the first read waits.
3. **Timers.** A slot that is still waiting for CONNECT after `ConnectTimeout` is closed. A connected slot whose keep-alive has run out is closed.

A pass reports whether it handled anything: a connection, a packet or a close. An idle pass makes the next pass wait. The wait is the lesser of the time left in the `Poll` call and `IdleWait`, and it is spent in the listener's `Accept`, or in the first slot's read when no slot is free. An idle broker therefore waits on its listener or its connection instead of spinning. A busy pass does not wait. The first pass of each `Poll` waits only when the previous pass was idle.

`Poll` returns:

| Status | Meaning |
|--------|---------|
| `ok` | The time passed. |
| `busy` | The call is made from the message handler. Nothing is done (see [The Application Side](#the-application-side)). |
| The listener's error | The listener failed with an error other than timeout and busy, for example `noConnection` when the listener is closed. It is returned at the end of the pass that saw it. |

An error of one client never reaches the caller. A malformed packet, a packet larger than `MaxPacketSize`, a read error, a peer close, a write error or timeout, and a timer that has run out each close only that client. The other clients stay connected, and each close is counted in [Statistics](#statistics).

`Poll(0)` makes exactly one pass, and it does not wait. A loop that calls `Poll(timeoutMs)` needs no sleep, because `Poll` does the waiting itself.

`Close()` closes every connection and the listener, and it returns the listener's status. It returns `busy` when called from the message handler.

`GetClientCount()` returns the number of clients that are connected. A slot that is still waiting for its CONNECT is not a client yet.

## Connections

The rules of the CONNECT handshake follow MQTT 3.1.1 section 3.1, and the order of the checks follows section 3.1.4:

- The first packet of a connection must be CONNECT. Any other first packet closes the connection with no CONNACK (MQTT-3.1.0-1, section 4.8).
- A malformed CONNECT, a wrong protocol name, or a reserved flag closes the connection with no CONNACK (MQTT-3.1.4-1, section 4.8).
- A protocol level other than 4 is answered with CONNACK 0x01, and the connection is closed (MQTT-3.1.2-2).
- An empty Client Identifier with Clean Session 0 is answered with CONNACK 0x02, and the connection is closed (MQTT-3.1.3-8).
- An empty Client Identifier with Clean Session 1 gets an identifier assigned by the broker (MQTT-3.1.3-6 and MQTT-3.1.3-7). The new client is then served as if it had sent that identifier.
- A Client Identifier longer than `MaxClientIdentifierLength` is answered with CONNACK 0x02, and the connection is closed (MQTT-3.1.3-9). The default of 23 bytes is the minimum that a server MUST allow (MQTT-3.1.3-5), and the builder refuses a smaller maximum.
- A Client Identifier that the client chose and that begins with `auto-` is answered with CONNACK 0x02, and the connection is closed. A server MUST allow only identifiers of letters and digits (MQTT-3.1.3-5), and may reject any other with CONNACK 0x02 (MQTT-3.1.3-9); the hyphen puts these outside that set. The text `auto-` is reserved for the identifiers that the broker assigns. An empty identifier is still assigned one.
- A CONNECT whose identifier is held by a connected client closes that client's connection first, and then the new connection is accepted (MQTT-3.1.4-2). The closed client gets no packet. The takeover is not counted as an error.
- A valid CONNECT is answered with CONNACK 0x00 (MQTT-3.1.4-4).
- A second CONNECT on a connected client is a protocol violation, and the connection is closed (MQTT-3.1.0-2).
- Without `Authenticator<T>()`, every user name and password is accepted, which section 3.1.4 allows as optional (step 3). With it, the rules are in [Authentication and Authorization](#authentication-and-authorization). A will is parsed, so a malformed one is refused. It is published when the connection ends only when the will module is built (see [Will Messages](#will-messages)). Without it, section 3.1.2.5 is not met.

**Assigned identifiers.** The text is `auto-` followed by the decimal number of a counter, which starts at 1 and is increased by one for each try. A number whose text a connected client already holds is skipped. The counter is deterministic and uses no randomness. Two empty identifiers therefore get `auto-1` and `auto-2`. The text is at most 15 bytes, within the 23-byte minimum. A client cannot choose an identifier that begins with `auto-` (see the CONNECT rules), so no client takes over an assigned one or gets its namespace under `TopicPrefixAuthorizer`.

**Session Present.** Session Present is 0 for every accepted connection of a broker without `SessionStore<Store>()`, and that includes a connection with Clean Session 0: the broker stores no session state, so it has nothing to report (section 3.2.2.2). With a session store that keeps sessions, the rule is the one of [Sessions](#sessions).

**Connect timeout.** A connection that has not sent CONNECT within `ConnectTimeout` is closed. The spec says "a reasonable amount of time" and gives no number (section 3.1.4, step 1), so the default of 10 seconds is the broker's choice.

**Keep-alive** (MQTT 3.1.2.10). A Keep Alive of K seconds, with K above 0, closes the connection when no complete packet has arrived for 1.5 times K seconds (MQTT-3.1.2-24). A PINGREQ counts as a packet, and it is answered with PINGRESP (section 3.12.4). A Keep Alive of 0 turns the keep-alive off, so the connection is not closed for inactivity.

**DISCONNECT** (section 3.14.4) closes the connection, and nothing is sent. A malformed DISCONNECT is a protocol error.

**Packets that close the connection.** A server must never receive a second CONNECT, CONNACK, PINGRESP, SUBACK or UNSUBACK (section 4.8, MQTT-4.8.0-1). The broker closes the connection when one arrives. With the QoS 2 module, PUBREC and PUBCOMP answer the broker's QoS 2 messages, and PUBREL is answered with PUBCOMP. Without it, the broker closes the connection on PUBREC, PUBREL and PUBCOMP. A PUBACK closes it too, unless the QoS 1 module is built, and then only a PUBACK that answers no message in flight does (see [Quality of Service](#quality-of-service)).

## Subscriptions

**SUBSCRIBE** (sections 3.8 and 3.9). The filters of one SUBSCRIBE are handled in order, and one SUBACK answers all of them with the packet identifier of the SUBSCRIBE (MQTT-3.8.4-1, MQTT-3.8.4-2 and MQTT-3.8.4-4). The SUBACK has one return code for each filter, in the same order (MQTT-3.9.3-1). Each code is one of these:

| Code | When |
|------|------|
| 0x00 | The subscription is granted at QoS 0. |
| 0x01 | The subscription is granted at QoS 1, when the builder has `QualityOfService(AtLeastOnce)` and the request is 1 or 2. |
| 0x02 | The subscription is granted at QoS 2, when the builder has `QualityOfService(ExactlyOnce)` and the request is 2. |
| 0x80 | The filter is not a valid Topic Filter (MQTT 4.7.1 and 4.7.3), or it is longer than `maxFilterLength`, or its client is at the per-client cap, or the pool has no free entry. Section 3.8.4 permits a failure code for a subscription (MQTT-3.8.4-5). |

Each granted filter gets the lower of its requested QoS and the QoS the builder allows (sections 3.8.4 and 3.9.3). Without `QualityOfService(AtLeastOnce)` that is QoS 0 whatever the request, with it a request of 2 is granted 1, and with `QualityOfService(ExactlyOnce)` it is granted 2 ([Quality of Service](#quality-of-service) describes the rule). Each refused filter counts once in `subscribeRefusals`, and a filter that the cap refuses counts once in `subscribeCapRefusals` instead.

A filter that is identical to one of the client's own entries replaces that entry, with the grant of the new SUBSCRIBE (MQTT-3.8.4-3). The SUBACK gives that grant for it.

**UNSUBSCRIBE** (sections 3.10 and 3.11). Each Topic Filter removes the entry of this client whose filter is equal to it, character by character (MQTT-3.10.4-1). The entries are removed before the UNSUBACK is sent, so no message is routed to a removed filter after it (MQTT-3.10.4-2). The UNSUBACK carries the packet identifier of the UNSUBSCRIBE, and it is sent even when no entry matched (MQTT-3.10.4-4 and MQTT-3.10.4-5). A Topic Filter that is not valid is a malformed packet, and it closes the connection.

**Freeing the entries.** The entries of a client are freed when its slot closes, for any reason. A takeover frees them too, and a client that connects later starts with none.

**Clean Session 0.** Without a session store, a Clean Session 0 connection has no stored session, so its subscriptions live only while it is connected. With a store that keeps sessions, the subscriptions are kept for the next connection (see [Sessions](#sessions)).

**The per-client cap.** `Subscriptions(count, maxFilterLength, perClient)` with `perClient` above 0 limits the entries that one client may hold in the pool. A filter that would take its client over the cap gets 0x80 (MQTT-3.8.4-5), and it is counted in `subscribeCapRefusals`. A filter identical to one the client holds replaces that entry, so it never counts against the cap (MQTT-3.8.4-3). An UNSUBSCRIBE frees room under the cap. `perClient` must not be above `count`. The broker counts a client's entries by walking the pool, so the cap takes no RAM and needs no bookkeeping: the walk costs one comparison per entry, and it runs for each new filter of a SUBSCRIBE and for each filter of a restore. With `perClient` 0, the default, nothing is counted, and the broker is the same as before the cap.

```cpp
#include <Adapter/SocketListenerAdapter.h>
#include <Protocols/Network/Mqtt/Broker.h>
#include <Protocols/Network/Mqtt/BrokerBuilder.h>
#include <Protocols/Network/Mqtt/MemoryBrokerSessionStore.h>
#include <Protocols/Network/Mqtt/SocketListener.h>
#include <System/System.h>
#include <Utilities/DataTypes.h>


// The clock of the broker, in milliseconds.
inline uint32 CappedMs() {
	return static_cast<uint32>(System::GetMs());
}


// Four clients, each with at most two entries in a pool of eight, and a store of four sessions of up to four filters. Four times two is not above
// eight, so GuaranteeRestore() holds, and the build checks it. A client that asks for a third filter gets 0x80 for it.
using CappedBroker = Mqtt::Broker<+[] {
	return Mqtt::BrokerBuilder()
		.Listener<Mqtt::SocketListener<>>()
		.Clock<&CappedMs>()
		.MaxClients(4U)
		.Subscriptions(8U, 32U, 2U)
		.GuaranteeRestore()
		.SessionStore<Mqtt::MemoryBrokerSessionStore<4U, 4U, 32U, 2U>>();
}>;
```

**The guarantee.** `GuaranteeRestore()` is opt-in. The build checks that a cap is set and that `MaxClients` times `perClient` is not above `count`, and it refuses the build otherwise. It changes nothing at run time. When it holds, a SUBSCRIBE within the cap and a Clean Session 0 restore within the cap never fail because the pool is full. The reason: each client holds at most `perClient` entries, a slot's entries are freed when the slot closes, and an offline session lives only in the store. So only the connected clients and the one in its CONNECT hold entries, the other slots hold at most `(MaxClients - 1) * perClient`, and `perClient` entries stay free for the slot that asks. Without `GuaranteeRestore()` nothing is checked, so a build with a larger `MaxClients * perClient` than `count` compiles and may fail a SUBSCRIBE for a full pool, with 0x80, as the pool does without a cap. A store that refuses a grant still gives 0x80 (see [Sessions](#sessions)).

**A stored session over the cap.** A stored session can hold more filters for one client than `perClient`, for example when the build changed between boots and the cap is smaller now. Its restore then fails with CONNACK 0x03, the connection is closed, and the session is kept as it was, as for a full pool. It counts in `sessionsRefused`, and not in `subscribeCapRefusals`. Nothing is restored in part, since a partial restore would tell the client that its session is present and lose filters.

## Routing

**Inbound PUBLISH** (sections 3.3 and 4.3). `PublishPacket::Decode` checks the Topic Name, which must not contain a wildcard and must not be empty (MQTT-3.3.2-2 and MQTT-4.7.3-1). A failure closes the publisher's connection as a protocol error. The message is then handled by its QoS:

- QoS 0 is routed.
- QoS 1 is acknowledged with a PUBACK that carries its packet identifier (section 4.3.2, MQTT-4.3.2-2). Once that PUBACK is written, the broker has taken ownership of the message, and the message is routed. A PUBACK that cannot be written closes the publisher, and the message is not routed.
- QoS 2 is handled by the QoS 2 module, when the builder has `QualityOfService(ExactlyOnce)` ([Quality of Service](#quality-of-service) describes it). Without the module, the connection is closed and counted in `closedByQualityOfServiceTwo`.

**Forwarding.** A message is routed to each matching client at the lower of its own QoS and the QoS granted to it (MQTT-3.8.4-6, and [Quality of Service](#quality-of-service)). Without the QoS 1 module every grant is QoS 0, so every forwarded message is QoS 0. A forwarded message always has RETAIN 0 (MQTT-3.3.1-9).

**Retained messages.** A PUBLISH with RETAIN 1 is routed as above, after it is stored when the builder has a store (see [Retained Messages](#retained-messages)). Without a store, the RETAIN flag is ignored.

**One copy per client.** A client that matches receives one copy of a message, even when several of its filters match (section 3.3.5 allows one copy for each matching subscription, and the broker sends one). The publisher is a client like the others. It receives its own message when one of its filters matches, since version 3.1.1 has no "no local" option. A filter that starts with a wildcard does not match a topic that starts with `$`, as the matcher of `Topic.h` gives.

**Writes.** The head of the message, which is the fixed header and the topic, is encoded into the shared send buffer for each subscriber, since a QoS 1 head has the subscriber's own Packet Identifier. Each subscriber gets the head, and then the payload, which is written straight from the publisher's receive buffer. A write that fails or times out closes that subscriber only, and routing goes on for the rest. The publisher's buffer stays valid until routing is done, even when the publisher is itself closed by a failed write to its own subscription.

**Size limit.** The whole packet, with its fixed header, is at most `MaxPacketSize` bytes. A larger inbound PUBLISH is refused by the receiver and closes its publisher as a protocol error. A larger message from the application is refused by `Publish` with `outOfRange`. With the default of 256 bytes, the largest payload of a PUBLISH to a topic of one byte is 250 bytes.

## Quality of Service

The QoS 1 and QoS 2 modules are built by `.QualityOfService(highest, inFlightPerClient)`. The default, `QualityOfService(Mqtt::QualityOfService::AtMostOnce)`, builds nothing: every grant is QoS 0, nothing is sent at QoS 1 or QoS 2, and the broker is the same size as before the modules. `AtLeastOnce` builds the QoS 1 module. `ExactlyOnce` builds the QoS 1 module and the QoS 2 module. With `AtLeastOnce`, the QoS 2 inbound table and the QoS 2 state of each entry take no RAM. A `highest` above 2 is refused at compile time.

**The grant** (sections 3.8.4 and 3.9.3). Each SUBSCRIBE filter is granted the lower of its requested QoS and the built QoS, and its return code is that QoS. A filter that replaces an identical one of the same client takes the new grant (MQTT-3.8.4-3). Without the module, the grant takes no RAM: the entry of the subscription pool has no field for it.

**The delivery** (sections 3.3.5 and 3.8.4). A message goes to a subscriber at the lower of its own QoS and the QoS granted to it (MQTT-3.8.4-6). When several filters of one client match the topic, the client gets one copy, at the highest grant among them (MQTT-3.3.5-1). A QoS 0 message is sent at QoS 0 to everyone. The application's `Publish`, a will, and a retained message sent after SUBACK follow the same rule (MQTT-3.3.1-6 and MQTT-3.3.1-8).

**The identifiers** (section 2.3.1). A PUBLISH at QoS 1 carries a Packet Identifier that the broker takes for its subscriber. The identifiers are kept per client, start at 1, go up to 65535 and wrap to 1, never use 0, and skip the identifiers that are still in flight to that client.

**The window.** The broker keeps the identifiers of a client's messages at QoS 1 and QoS 2 that are not yet acknowledged (a PUBACK for QoS 1, a PUBCOMP for QoS 2), up to `inFlightPerClient`, which is 4 by default. When a subscriber's window is full, the message is not sent to that subscriber, and `messagesWindowFull` counts it, unless the subscriber is a Clean Session 0 client with a stored session: then the message waits in the store, and it is sent when the window has room ([Sessions](#sessions)). The other subscribers still get it. Section 3.1.1 has no flow control, so the window is a limit of this broker and not a rule of the protocol. The broker does not send the message at QoS 0 instead, since that would break the delivery rule above.

**Acknowledgements** (sections 3.4, 4.3.2 and 4.8). A PUBACK whose identifier is in flight frees it, and `acknowledgementsReceived` counts it (MQTT-2.3.1-3). A PUBACK for an identifier that is not in flight closes the connection as a protocol error, since a PUBACK must answer a PUBLISH that the server sent (MQTT-2.3.1-6, and MQTT-4.8.0-1 for the close). Without the module, every PUBACK closes the connection, as before.

**Outbound QoS 2** (sections 3.5 to 3.7 and 4.3.3). With `ExactlyOnce`, a message to a subscriber granted 2 is sent at QoS 2, with the subscriber's next identifier, and its entry waits for the subscriber's PUBREC. The broker answers the PUBREC with a PUBREL that has the same identifier, and the entry then waits for the PUBCOMP, which frees it (MQTT-4.3.3-1). A subscriber granted 1 gets the message at QoS 1, and one granted 0 at QoS 0. The broker closes the subscriber's connection as a protocol error (MQTT-4.8.0-1) when the subscriber sends a PUBREC for an identifier that is not in flight, or for a QoS 1 entry, or a second PUBREC for an entry, or a PUBCOMP before the PUBREC of its entry, or a PUBCOMP for an identifier that is not in flight, or a PUBACK for a QoS 2 entry. A message whose subscriber's window is full is not sent to it, and `messagesWindowFull` counts it, as at QoS 1, except for a kept session, which queues it (see Sessions).

**Inbound QoS 2** (section 4.3.3). With `ExactlyOnce`, a PUBLISH at QoS 2 from a client follows the receiver's steps of section 4.3.3. When its identifier is new, the identifier is stored in the client's inbound table, the message is routed once (the authorizer, the retained store, the handler and the delivery at the lower QoS, as above), and then PUBREC is sent with the identifier. When the identifier is already in the table, the message is a resend: it is answered with PUBREC again and it is not routed, since the identifier decides this and not the DUP flag (MQTT-4.3.3-2). A PUBREL frees its identifier and is answered with PUBCOMP, even when the identifier was not held. The inbound table has `inFlightPerClient` entries. Section 3.1.1 has no receive maximum, so the table is the bound on the messages that wait for their PUBREL. When it is full, the connection is closed before the message is routed, and `closedByInboundFull` counts the close. A message that the authorizer refuses is answered with PUBREC and PUBCOMP as usual (MQTT-3.3.5-2), and it is not routed.

**No resend within a connection.** A message in flight is not sent again while the connection lives. Section 4.4 asks for a resend only when a Clean Session 0 client reconnects (MQTT-4.4.0-1), and that needs the session store, which is not built yet. Every close of the connection clears its window and its inbound identifiers, and the messages in flight are dropped with it.

**The application.** `Publish(topic, payload, options)` takes a `Mqtt::PublishOptions` with the `quality` and the `retain` flag. A quality above the built one returns `notSupported`, and nothing is sent. The `Publish` that takes a `bool` sends at QoS 0.

```cpp
#include <Protocols/Network/Mqtt/Broker.h>
#include <Protocols/Network/Mqtt/BrokerBuilder.h>
#include <Protocols/Network/Mqtt/Packet.h>
#include <Protocols/Network/Mqtt/SocketListener.h>
#include <System/System.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <span>


inline uint32 QualityMonotonicMs() {
	return static_cast<uint32>(System::GetMs());
}


using QualityBroker = Mqtt::Broker<+[] {
	return Mqtt::BrokerBuilder()
		.Listener<Mqtt::SocketListener<>>()
		.Clock<&QualityMonotonicMs>()
		.Subscriptions(16U, 64U)
		.QualityOfService(Mqtt::QualityOfService::AtLeastOnce, 4U);
}>;


// Sends a reading at QoS 1. A subscriber granted 0 gets it at QoS 0. A quality above the built QoS would return notSupported.
inline ResultStatus PublishReading(QualityBroker& broker, std::span<const uint8> reading) {
	Mqtt::PublishOptions options;
	options.quality = Mqtt::QualityOfService::AtLeastOnce;
	return broker.Publish("sensor/temperature", reading, options);
}
```

With `ExactlyOnce` the same builder takes the QoS 2 module, and a command sent at QoS 2 reaches each subscriber granted 2 once:

```cpp
#include <Protocols/Network/Mqtt/Broker.h>
#include <Protocols/Network/Mqtt/BrokerBuilder.h>
#include <Protocols/Network/Mqtt/Packet.h>
#include <Protocols/Network/Mqtt/SocketListener.h>
#include <System/System.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <span>


inline uint32 CommandMonotonicMs() {
	return static_cast<uint32>(System::GetMs());
}


using CommandBroker = Mqtt::Broker<+[] {
	return Mqtt::BrokerBuilder()
		.Listener<Mqtt::SocketListener<>>()
		.Clock<&CommandMonotonicMs>()
		.Subscriptions(16U, 64U)
		.QualityOfService(Mqtt::QualityOfService::ExactlyOnce, 4U);
}>;


// Sends a command at QoS 2. A subscriber granted 1 gets it at QoS 1, and one granted 0 at QoS 0.
inline ResultStatus PublishCommand(CommandBroker& broker, std::span<const uint8> command) {
	Mqtt::PublishOptions options;
	options.quality = Mqtt::QualityOfService::ExactlyOnce;
	return broker.Publish("device/command", command, options);
}
```

## Retained Messages

A retained message (MQTT 3.1.1 section 3.3.1.3) is the last message that a client published to a topic with RETAIN 1. The broker keeps it, so a client that subscribes later still gets it. The module is built only when the builder has a store, with `.Retained<Store>()`, and the store is held by value:

```cpp
#include <Protocols/Network/Mqtt/Broker.h>
#include <Protocols/Network/Mqtt/BrokerBuilder.h>
#include <Protocols/Network/Mqtt/MemoryRetainedStore.h>
#include <Protocols/Network/Mqtt/SocketListener.h>
#include <System/System.h>
#include <Utilities/DataTypes.h>


inline uint32 MonotonicMs() {
	return static_cast<uint32>(System::GetMs());
}


// The RAM store of 16 retained messages, each with a topic of up to 64 bytes and a payload of up to 256 bytes.
using RetainedBroker = Mqtt::Broker<+[] {
	return Mqtt::BrokerBuilder()
		.Listener<Mqtt::SocketListener<>>()
		.Clock<&MonotonicMs>()
		.Retained<Mqtt::MemoryRetainedStore<16U, 64U, 256U>>();
}>;
```

`MemoryRetainedStore<Count, MaxTopicLength, MaxPayloadBytes>` (`MemoryRetainedStore.h`) holds `Count` messages in one fixed array. It uses RAM for `Count` entries of `MaxTopicLength` plus `MaxPayloadBytes` bytes each, with a little bookkeeping, and no heap. When a message is deleted, the last message moves into its place, so the messages stay at indices 0 to `GetCount()` minus 1 with no hole.

A store must satisfy `Mqtt::RetainedStore` (`RetainedStore.h`), which has these rules:

- `Store(topic, payload, quality)` keeps one message for each topic. A `Store` for a topic that has a message replaces it (MQTT-3.3.1-5).
- An empty payload removes the topic's message and returns `ok`, whether or not there was one. A zero-byte message is never kept (MQTT-3.3.1-10 and MQTT-3.3.1-11).
- A new topic with no room returns `filled` and keeps nothing.
- A topic or payload larger than the store holds returns `outOfRange` and keeps nothing.
- A `Store` that fails also removes the topic's older message. The spec lets a server drop a QoS 0 retained message, and then the older one must go too (MQTT-3.3.1-7). It does not let a server drop a QoS 1 retained message (MQTT-3.3.1-5), so a store must be sized for the QoS 1 retained messages that clients send.
- `GetCount() const` returns the number of messages. `Get(index) const` returns a `RetainedMessage` with the topic, the payload and the quality, for each index below that count.
- `Clear()` removes every message.
- The views that `Get` returns are valid until the next `Store` or `Clear`.

**The broker's rules.** Each one is in the section of the spec that it follows:

- A PUBLISH from a client with RETAIN 1 is stored, and then it is routed as an ordinary message. It goes at RETAIN 0 to the subscriptions that already exist (MQTT-3.3.1-9). A zero-byte message is routed too (MQTT-3.3.1-10).
- After the SUBACK of a SUBSCRIBE, each granted filter gets the stored messages that match it, with RETAIN 1 (MQTT-3.3.1-6 and MQTT-3.3.1-8). A filter that replaces an identical one gets them again (MQTT-3.8.4-3). A filter that got 0x80 gets none.
- Each one goes at the lower of its stored QoS and the grant of the filter (MQTT-3.8.4-6). Without the QoS 1 module that is QoS 0.
- A store that refuses a message (`filled` or `outOfRange`) does not stop the routing: the message is routed, and `retainedStoreMisses` counts the miss. A QoS 1 message that the store refuses breaks MQTT-3.3.1-5, which requires the store to keep it, so size the store for the QoS 1 retained messages.
- A stored message whose whole packet is larger than `MaxPacketSize` is skipped and counted in `retainedSkipped`. A broker that receives a message takes only messages that fit, so such a message comes only from a store filled from outside the broker.
- `Publish(topic, payload, true)` stores the message in the same way, at QoS 0.

**A store of your own.** A user's store satisfies the same concept. The broker builds the store with no argument, so the storage that the store uses is a static object, which the store type names. This example forwards to a RAM store that lives in a static object, so the messages outlive the broker:

```cpp
#include <Protocols/Network/Mqtt/MemoryRetainedStore.h>
#include <Protocols/Network/Mqtt/Packet.h>
#include <Protocols/Network/Mqtt/RetainedStore.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <span>
#include <string_view>


// A store of the application's own. Its messages are kept in a static RAM store of 8 messages, each with a topic of 64 bytes and a payload of
// 256 bytes.
class ForwardingRetainedStore {
public:
	ResultStatus Store(std::string_view topic, std::span<const uint8> payload, Mqtt::QualityOfService quality) {
		return Shared().Store(topic, payload, quality);
	}


	std::size_t GetCount() const {
		return Shared().GetCount();
	}


	Mqtt::RetainedMessage Get(std::size_t index) const {
		return Shared().Get(index);
	}


	void Clear() {
		Shared().Clear();
	}


private:
	static Mqtt::MemoryRetainedStore<8U, 64U, 256U>& Shared() {
		static Mqtt::MemoryRetainedStore<8U, 64U, 256U> store;
		return store;
	}
};


static_assert(Mqtt::RetainedStore<ForwardingRetainedStore>, "ForwardingRetainedStore must satisfy Mqtt::RetainedStore");
```

The builder takes it the same way, as `.Retained<ForwardingRetainedStore>()`. A store that must be given its storage at run time, through a constructor argument, does not fit this form, because the broker builds the store with no argument.

**The EBDB store** is `EbdbRetainedStore<count, maxTopic, maxPayload>` (`EbdbRetainedStore.h`). It keeps the retained messages in an EBDB tree (`Utilities/Database/EBDB`), so they survive a reboot, and a subscriber after the reboot still gets them. The header includes EBDB, so only a program that names the store in `Retained<EbdbRetainedStore<...>>()` compiles it, and the MQTT headers do not include EBDB.

- **The RAM mirror and the write-through.** The store holds a `MemoryRetainedStore` with the same capacities, and serves every read from it. Each `Store` that replaces, adds or removes a message, and each `Clear`, is one batch that is written before the call returns.
- **`Load()` before `Poll`.** The application calls `Load()` after it opens the database, and before the broker's first `Poll`. A tree that does not exist yet is an empty store. Before a `Load` that succeeds, every change is refused with `noInit`, so the store never writes over a tree it has not read.
- **The store is given to the broker by value.** Build the store, call `Load()`, and then pass `std::move(store)` to the broker's constructor, as `Broker broker(listener, std::move(store))`. The broker keeps the moved store for its life. The constructor with the listener alone needs the retained store to be default-constructible, which this store is not. Both forms need the session store to be default-constructible.
- **`GetPersistenceStatus()` through `GetRetainedStore()`.** The `void` members cannot report a failed write, so a failure sets the persistence status, which keeps the status of the first failed write until the next `Load()`. The application reads it through the broker: `broker.GetRetainedStore().GetPersistenceStatus()`. `Store` returns its own status as well. A failed write leaves RAM as it was, so the store does not hold a message that the tree does not.
- **The record layout (format version 1).** Keys are bytes. Key `0x01` followed by the topic is a retained message, so a topic has one key, and a new message for the topic replaces the older one (MQTT-3.3.1-5). Its value is the QoS (1 byte), then the payload. Key `0x03` is the format version, 1.
- **The order.** Within one boot the messages are in the order of `MemoryRetainedStore`, which `RetainedStore.h` does not promise. After a `Load` they are in the byte order of their topics, since the tree gives the keys in that order.
- **Limits.** A topic of `n` bytes takes a key of `n + 1` bytes, so the database's `maximumKeyBytes` must reach the longest topic plus 1. A topic that does not fit, and a topic or payload that the store does not hold, return `outOfRange` before anything is written. A value is the QoS and the payload, so the database's `maximumValueBytes` must reach `1 + maxPayload`. A value longer than `maximumInlineValueBytes` is kept in overflow pages, so the inline limit does not bound the store.
- **A failed write and the older message.** `RetainedStore.h` asks a store to remove the older message of a topic when it refuses a new one (rule 5). A failed write is not a refusal the store can act on: the older message stays in RAM and in the tree, so a subscriber can get it after a newer message was refused. The newer message is not kept, so MQTT-3.3.1-5 is broken for a QoS 1 message that the store cannot write, as the concept already says for a store that cannot keep it.
- **The flash cost.** A retained PUBLISH that changes the store costs one batch and one commit: a message that replaces, adds or removes one. A retained PUBLISH that the store refuses, with `filled`, or with `outOfRange` for a topic that has no message, and an empty payload for a topic that has no message, cost nothing. `Clear` is one batch for all its keys.

The example opens the database on the device's `IFileSystem`, creates it on the first boot, loads the store and runs the broker. The arena is `EBDB::Database::RequiredArenaBytes(config)` bytes, aligned for 16 bytes, and the cursor workspace is `2 * maximumKeyBytes` bytes. Both must outlive the broker.

```cpp
#include <Protocols/Network/Mqtt/Broker.h>
#include <Protocols/Network/Mqtt/BrokerBuilder.h>
#include <Protocols/Network/Mqtt/EbdbRetainedStore.h>
#include <Protocols/Network/Mqtt/SocketListener.h>
#include <System/System.h>
#include <Utilities/Database/EBDB/Config.h>
#include <Utilities/Database/EBDB/Database.h>
#include <Utilities/DataTypes.h>
#include <Utilities/FileSystem/Contract/IFileSystem.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <span>
#include <utility>


inline uint32 MonotonicMs() {
	return static_cast<uint32>(System::GetMs());
}


// The store of the retained messages: 16 messages, each with a topic of up to 15 bytes and a payload of up to 256 bytes.
using PersistentRetainedStore = Mqtt::EbdbRetainedStore<16U, 15U, 256U>;


// A broker with QoS 2 whose retained messages survive a reboot.
using PersistentBroker = Mqtt::Broker<+[] {
	return Mqtt::BrokerBuilder()
		.Listener<Mqtt::SocketListener<>>()
		.Clock<&MonotonicMs>()
		.QualityOfService(Mqtt::QualityOfService::ExactlyOnce, 4U)
		.Retained<PersistentRetainedStore>();
}>;


// The database's configuration. Its maximumKeyBytes reaches the longest topic plus its prefix, and its maximumValueBytes the quality plus the
// longest payload.
inline EBDB::Config PersistentConfig() {
	EBDB::Config config;
	config.maximumKeyBytes = 16U;
	config.maximumValueBytes = 257U;
	return config;
}


// Opens the database, or creates it on the first boot.
inline Result<EBDB::Database> OpenOrCreate(IFileSystem& fileSystem, std::span<uint8> arena) {
	const EBDB::Config config = PersistentConfig();
	Result<EBDB::Database> opened = EBDB::Database::Open(fileSystem, "MQTT", config, arena);
	if (opened.IsOk() || opened.Error() != ResultStatus::noSuchFileOrDirectory) {
		return opened;
	}

	return EBDB::Database::Create(fileSystem, "MQTT", config, 0x4D515454U, arena);
}


// Loads the retained messages of the last boots, and serves the broker on the listener. A message that a client retained before the reboot is sent
// to the subscribers that come after it.
ResultStatus RunPersistentBroker(IFileSystem& fileSystem, std::span<uint8> arena, std::span<uint8> workspace, Mqtt::SocketListener<>& listener) {
	Result<EBDB::Database> database = OpenOrCreate(fileSystem, arena);
	if (!database.IsOk()) {
		return database.Error();
	}

	PersistentRetainedStore store(database.Value(), "retained", workspace);
	const ResultStatus loaded = store.Load();
	if (loaded != ResultStatus::ok) {
		return loaded;
	}

	PersistentBroker broker(listener, std::move(store));
	return broker.Poll(1000U);
}
```

## Will Messages

A will (MQTT 3.1.1 section 3.1.2.5) is a message that the broker publishes for a client when the client's connection closes without a DISCONNECT. The module is built only when the builder has `.Will(maxTopicLength, maxPayloadBytes)`, and it is off by default:

```cpp
#include <Protocols/Network/Mqtt/Broker.h>
#include <Protocols/Network/Mqtt/BrokerBuilder.h>
#include <Protocols/Network/Mqtt/SocketListener.h>
#include <System/System.h>
#include <Utilities/DataTypes.h>
#include <string_view>


inline uint32 MonotonicMs() {
	return static_cast<uint32>(System::GetMs());
}


// The application's reaction to the will of a device. Its definition belongs to the application.
void ApplyOffline(std::string_view clientIdentifier);


// The broker with wills: each slot keeps a topic of up to 64 bytes and a payload of up to 128 bytes, which are the defaults of Will().
using WillBroker = Mqtt::Broker<+[] {
	return Mqtt::BrokerBuilder()
		.Listener<Mqtt::SocketListener<>>()
		.Clock<&MonotonicMs>()
		.Will(64U, 128U);
}>;


// The handler sees a will as a PUBLISH from the device's client identifier, before the will is routed.
inline void WatchWills(WillBroker& broker) {
	broker.SetMessageHandler([](const WillBroker::Message& message) {
		if (message.topic == "sensor/status") {
			ApplyOffline(message.clientIdentifier);
		}
	});
}
```

With the module off, the broker parses a will in CONNECT and ignores it, so no will is published. That does not meet section 3.1.2.5. The size of the broker is then the same as before the module, and [Statistics](#statistics) has no will counters.

`Will(maxTopicLength, maxPayloadBytes)` gives each slot the storage for one will: its topic, its payload, its QoS and its retain flag. Both lengths are fixed at compile time, and nothing is allocated.

**When a will is taken.** A CONNECT with the Will Flag keeps its will once its CONNACK 0x00 is written:

- A will topic that is not a Topic Name closes the connection with no CONNACK. A topic with a wildcard, or an empty topic, is refused (MQTT-3.1.3-10, MQTT-4.7.1-1 and MQTT-4.7.3-1). This check runs with or without the module.
- A will whose topic or payload is larger than the storage is answered with CONNACK 0x03, Server unavailable, and the connection is closed. The refusal is counted in `willsRefused` and in `refused`. Section 3.2.2.3 has no code for a will that is too large, so 0x03 is the closest one.

**When a will is published.** The will is published when the connection closes for any reason except a DISCONNECT (MQTT-3.1.2-8). The closes that publish it are these:

- a peer close, and a read or write error;
- the keep-alive timeout;
- a protocol error, including a packet larger than `MaxPacketSize`;
- a takeover, when a client with the same identifier connects. Section 3.1.4 closes the older connection (MQTT-3.1.4-2).

A DISCONNECT discards the will without publishing it (MQTT-3.1.2-10 and MQTT-3.14.4-3), and it counts `willsDiscarded`. A slot whose CONNECT did not complete has no will. `Close()` publishes no will. Section 3.1.2.5 allows a server to defer wills at shutdown, and the list of that section does not name a shutdown, so the broker drops them on purpose.

**How a will is published.** The will goes out as a PUBLISH from the client's identifier. When its RETAIN flag is set and the builder has a store, it is kept as the retained message of its topic (MQTT-3.1.2-17). The handler of `SetMessageHandler` sees it, with its QoS, its RETAIN flag and the client identifier. It is then routed with RETAIN 0 to the matching subscribers, each at the lower of the will's QoS and its grant (see [Quality of Service](#quality-of-service)). The closed client gets nothing, since its connection is gone.

**Wills during routing.** A close can happen while a message is being routed, when a subscriber's write fails. A will is never published inside the routing or inside a handler, since those hold the buffers. Its will waits in its slot instead, and the slot is not free until the will is out. The waiting wills are published at these points: after each slot's receive, once that packet is released; at the end of the timers of each pass; and after `Publish`, when it is not called from the handler. A will that is published can close another subscriber, whose will then waits too, and the publishing goes on until no will waits. Each client's will is published once, so this ends. `GetPendingWillCount()` returns the number of wills that wait, which is zero whenever `Poll` and `Publish` return.

## Authentication and Authorization

The broker checks the logins and the topics with two policies (MQTT 3.1.1 sections 3.1.4, 3.2.2.3, 3.3.5, 3.9.3 and 5.4). Each policy is a concept in `BrokerAuthentication.h`, as the retained store is a concept in `RetainedStore.h`. The broker calls the members by name, with no virtual call, and holds the policy by value. Both are off by default: without them, every CONNECT is accepted and every PUBLISH and SUBSCRIBE is allowed, and the broker holds two empty classes that it never calls.

- `Mqtt::Authenticator<A>` has `Authenticate(clientIdentifier, userName, password)`, which returns a `ConnectReturnCode`. The allowed results are `Accepted`, `BadUserNameOrPassword` (0x04) and `NotAuthorized` (0x05). Any other result is sent as 0x05.
- `Mqtt::Authorizer<A>` has `MayPublish(clientIdentifier, topic)` and `MaySubscribe(clientIdentifier, filter)`, each returning `bool`.

The rules of the broker's use of them:

- **Authenticate** runs after the identifier rules and before the takeover. A refusal is answered with its CONNACK, and the connection is closed (section 3.1.4, step 3). A refused client does not take over a connected client with the same identifier, since the takeover follows only a CONNECT that is accepted (MQTT-3.1.4-2).
- **MayPublish** is checked for each PUBLISH from a client. A refused QoS 1 message still gets its PUBACK, and a refused QoS 2 message its PUBREC and then its PUBCOMP, since section 3.3.5 allows a positive acknowledgement for a message the server does not authorize (MQTT-3.3.5-2). The message is then dropped: it is not routed, not stored as a retained message, and not given to the handler. It is counted in `publishPolicyDrops`.
- **MaySubscribe** is checked for each filter of a SUBSCRIBE. A refused filter gets 0x80 (section 3.9.3), and the other filters are handled as usual. It is counted in `subscribePolicyRefusals`, not in `subscribeRefusals`. It is checked again for each stored filter when a Clean Session 0 client resumes, and a refused one is removed from the store ([Sessions](#sessions), the restore check).
- **The cap.** The authorizer says which filters a client may subscribe to, but not how many. One client that subscribes until the pool is full makes every other SUBSCRIBE fail with 0x80, and every Clean Session 0 resume fail with CONNACK 0x03 for as long as it stays connected. `Subscriptions(count, maxFilterLength, perClient)` is the defense against that, since it bounds the entries of each client, and `GuaranteeRestore()` checks at build that the pool holds all the clients at their caps. The rule is in [Subscriptions](#subscriptions). The cap works without an authenticator, but it limits what one client may take from the pool, not who the client is.
- **Will.** The topic of a will is checked once, at CONNECT, with MayPublish. A refused topic gets CONNACK 0x05 and the connection is closed, since section 3.1.4, step 3 allows the authorization checks at CONNECT. The will is not checked again when it is published.
- **Publish from the application** is not checked, since the application is trusted.

The builder takes the policies as `.Authenticator<T>()` and `.Authorizer<T>()`, and each one checks its concept at compile time with a message that starts with `MQTT: `. The two shipped wrappers are these.

**StaticCredentials** is an authenticator over a constant table of user names and passwords. The table is a `std::array` of `Mqtt::Credential` in an `inline constexpr` object, and the wrapper takes it as a reference template argument. The reason for a reference is that a `Credential` holds `std::string_view` members, which a template argument cannot take by value. The table is read-only data, so it lives in flash on a microcontroller, and the wrapper holds no copy: its size does not depend on the table. The password is compared over the stored length, byte by byte, with no exit at the first difference, and a length that differs counts as a difference. Every entry is compared. A missing user name or a missing password does not match, and each case that does not match gets `BadUserNameOrPassword` (0x04). The user name is compared with an ordinary comparison, since a user name is not a secret.

The Client Identifier is bound to the entry of the table. A `Credential` has a `clientIdentifier` field after its password. When it is empty, the CONNECT must give the entry's user name as its Client Identifier, so `alice` logs in as `alice` and not as `bob`. When it is not empty, the CONNECT must give that identifier, and the user name is not allowed as the identifier. A client that gives a right password with the wrong identifier gets `BadUserNameOrPassword` (0x04), not `NotAuthorized` (0x05). The reason is that 0x05 would tell a client that holds a guessed password that the password was right, so every refusal of this wrapper is 0x04. The identifier is compared after the password, with no comparison skipped. An identifier that the broker assigns is never the user name, so an empty CONNECT identifier does not log in under an entry with an empty `clientIdentifier`.

**TopicPrefixAuthorizer** allows a client to publish and subscribe only under `<clientIdentifier>/`. It is safe only together with an authenticator that binds the Client Identifier to the login, such as `StaticCredentials`. The prefix is the identifier that the client chose, so with no binding a client with the password of `alice` could send `bob` and be granted `bob/`. The builder refuses this authorizer with `NoAuthenticator` at build time (see the table of mistakes below), and it cannot tell that another authenticator leaves the identifier unbound. For a wildcard filter the rule follows from the prefix. A filter is granted when it begins with the client's prefix, so its first level is the client's own identifier, written out. The levels after it may hold `+` and `#`, and every Topic Name that such a filter matches begins with the prefix, or is the bare identifier, which no client may publish to. So `+/x` and `#` are refused for every client, and `alice/+/x` is granted to `alice` alone. A client whose identifier is empty, or holds `/`, `+` or `#`, has no namespace of its own, and it is refused every topic and every filter.

```cpp
#include <Protocols/Network/Mqtt/BrokerAuthentication.h>
#include <Protocols/Network/Mqtt/ConnectPacket.h>
#include <Utilities/DataTypes.h>
#include <optional>
#include <span>
#include <string_view>


// Refuses every CONNECT without a user name, with NotAuthorized (0x05), and accepts the others. The member names and signatures are the ones of
// the concept, and the other arguments are not needed for this rule.
class RequireUserNameAuthenticator {
public:
	Mqtt::ConnectReturnCode Authenticate(std::string_view /*clientIdentifier*/, std::optional<std::string_view> userName,
		std::optional<std::span<const uint8>> /*password*/) {
		if (!userName.has_value()) {
			return Mqtt::ConnectReturnCode::NotAuthorized;
		}

		return Mqtt::ConnectReturnCode::Accepted;
	}
};


static_assert(Mqtt::Authenticator<RequireUserNameAuthenticator>);
```

A broker with the two shipped wrappers is built as follows. The clock is the same as in [Building a Broker](#building-a-broker):

```cpp
#include <Protocols/Network/Mqtt/Broker.h>
#include <Protocols/Network/Mqtt/BrokerAuthentication.h>
#include <Protocols/Network/Mqtt/BrokerBuilder.h>
#include <Protocols/Network/Mqtt/SocketListener.h>
#include <System/System.h>
#include <Utilities/DataTypes.h>
#include <array>


inline constexpr std::array<Mqtt::Credential, 2U> users{ { { "device", "token-1", "" }, { "gateway", "token-2", "" } } };


inline uint32 MonotonicMs() {
	return static_cast<uint32>(System::GetMs());
}


using Broker = Mqtt::Broker<+[] {
	return Mqtt::BrokerBuilder()
		.Listener<Mqtt::SocketListener<>>()
		.Clock<&MonotonicMs>()
		.Authenticator<Mqtt::StaticCredentials<2U, users>>()
		.Authorizer<Mqtt::TopicPrefixAuthorizer>();
}>;
```

A user's own policy is a class with the members of its concept, and it is checked with `static_assert`, as the example above does. The statistics of the two modules are in the table of [Statistics](#statistics).

## Sessions

A session store keeps the state of the Clean Session 0 clients between their connections (MQTT 3.1.1 sections 3.1.2.4, 3.2.2.2, 4.1 and 4.3.3). It is a concept of its own, in `BrokerSessionStore.h`, and the broker holds it by value, as it holds the retained store. The default is `NoBrokerSessionStore`, which keeps nothing and costs nothing. `SessionStore<Store>()` chooses a store that keeps sessions. `MemoryBrokerSessionStore.h` is the RAM store.

**The concept.** A store is a type with `static constexpr bool keepsSession`. With `keepsSession` true, it also has these members. A session is named by a handle, which is valid until its `Discard`:

- `Find(clientIdentifier)`, the handle of the session of an identifier, or nothing.
- `Create(clientIdentifier)`, an empty session. It returns `filled` when the store is full.
- `Discard(session)`, which frees the session and everything it holds.
- `AddSubscription(session, filter, granted)` and `RemoveSubscription(session, filter)`, with `ForEachSubscription(session, visit)` to read them back.
- `HoldInbound(session, packetIdentifier)`, `ReleaseInbound(session, packetIdentifier)`, `IsInboundHeld(session, packetIdentifier)` and `ForEachInbound(session, visit)` for the QoS 2 identifiers that were received and whose PUBREL has not come (section 4.3.3).
- `AddMessage(session, message)`, `GetMessageCount(session)` and `GetMessage(session, messageHandle)` for the messages of a session, in their order, with a copy of each topic and payload. `MarkMessageSent`, `GetMessageState`, `SetMessageState`, `RemoveMessage` and `GetInFlightMessageCount` work on the identifiers of the messages that were sent (sections 3.1.2.4, 4.3.2, 4.3.3 and 4.4), and `ForEachSession(visit)` visits the sessions that are in use.

The message rules are numbered 10 to 17 in `BrokerSessionStore.h`. The main ones are these. A message has a state: `queued`, waiting to be sent, then `awaitingAcknowledge` for a QoS 1 message, `awaitingReceived` for a QoS 2 message, and `awaitingComplete` once its PUBREC came. A QoS 0 message is never stored. A message is kept with a copy of its topic and payload, so it can be sent again after a reconnect. The messages keep their order, and `GetMessage` gives them in it (section 4.6).

The rules are numbered in `BrokerSessionStore.h`. The main ones are these. A session is kept per Client Identifier, and `Create` never returns a handle that is in use. A replacement of a filter keeps its place in the order of `ForEachSubscription`. A store that survives a reboot keeps everything above, and the broker finds each session again with `Find`. `ForEachInbound` is one member more than the list of issue #163, since the broker restores the held identifiers with it.

**`MemoryBrokerSessionStore`** keeps its sessions in fixed arrays, with no heap and no exception:

The template is `MemoryBrokerSessionStore<Sessions, SubscriptionsPerSession, MaxFilterLength, InboundPerSession, MaxClientIdentifierLength, MessagesPerSession, MessageBytesPerSession, KeepsLastSeen>`. The last four are optional: `MaxClientIdentifierLength` is 23 when it is left out, `MessagesPerSession` is 8, `MessageBytesPerSession` is 512, and `KeepsLastSeen` is `false`. Their order keeps the four-argument form of the first version. The two message bounds are the number of messages a session holds, and the bytes that their topics and payloads take together in that session. A message that does not fit the bytes is refused with `filled`, and one that is larger than the whole budget with `outOfRange`.

`KeepsLastSeen` is `true` for a store that `SessionExpiry()` (below) can use. It keeps the time that each session was last seen, which is a `uint32` per session. With it `false` the field is not there, so the sizes in the table are the ones of a store without expiry. The broker refuses `SessionExpiry()` with a store that does not keep the times.

Its size, in bytes, on a 64-bit host with GCC 15:

| Store | Size |
|-------|------|
| `MemoryBrokerSessionStore<1U, 1U, 8U, 1U>` (with the message defaults) | 792 |
| `MemoryBrokerSessionStore<2U, 4U, 32U, 2U>` (with the message defaults) | 1920 |
| `MemoryBrokerSessionStore<4U, 8U, 32U, 2U>` (with the message defaults) | 4608 |
| `MemoryBrokerSessionStore<2U, 4U, 32U, 2U, 23U, 2U, 64U>` | 736 |

The message defaults cost 512 bytes of topic and payload copies per session, plus about 200 bytes of message entries. A store for a small broker can name fewer messages and bytes, as the last row does.

A broker with a store that keeps sessions is 16 bytes larger per slot, for the attachment of its connection, and 28 bytes larger in `Statistics`, for its seven session and message counts. A broker without one is the same size as before the module.

**The CONNECT matrix.** The checks of section 3.1.4 come first, as in [Connections](#connections), and the takeover follows (MQTT-3.1.4-2). Then the session is attached:

| Clean Session | Stored session | Result | Session Present |
|---------------|----------------|--------|-----------------|
| 1 | none | accepted | 0 (MQTT-3.2.2-1) |
| 1 | yes | accepted, and the stored session is discarded (MQTT-3.1.2-6) | 0 |
| 0 | yes | accepted, the subscriptions and held QoS 2 identifiers are restored | 1 (MQTT-3.2.2-2) |
| 0 | none | accepted, an empty session is created | 0 (MQTT-3.2.2-3) |
| 0 | yes, the pool or the inbound table has no room, or a client has more filters than the per-client cap | CONNACK 0x03, the stored session is kept | not sent |
| 0 | none, the store is full | CONNACK 0x03, nothing is created | not sent |

A refused restore frees the pool entries that it made, and the store is only read, so the stored session is unchanged. It counts in `sessionsRefused` and in `refused`. An empty Client Identifier with Clean Session 0 is still CONNACK 0x02, before the store is looked at (MQTT-3.1.3-8).

**The restore check.** With an authorizer built, a Clean Session 0 resume asks `MaySubscribe(clientIdentifier, filter)` for each stored filter, the same call that a SUBSCRIBE makes (MQTT 3.9.3). A filter that is refused now is not restored, so it gets no messages. Once the restore has succeeded, the refused filter is removed from the store and counted in `subscribePolicyRefusals`. The removal runs after a walk of the store, not during it, since a store may not change during a walk. So each refused filter is removed after its own walk, and the walk runs again until none is left. A restore that fails removes nothing. A refused filter does not refuse the CONNECT: Session Present is still 1, and the other filters work. A queued message that a refused filter matched is still delivered. The broker does not know which filter matched it, and the message was authorized when it was queued. Without an authorizer nothing changes, and the check costs nothing.

**Session expiry.** Section 3.1.2.4 allows a server to discard session state by an automated response to defined conditions, and `SessionExpiry(disconnectedMs)` is that response. It is off by default. The builder refuses it with a store that does not keep sessions, with a store that does not keep the last-seen times (`KeepsLastSeen` in the memory store, `keepsLastSeen` in the concept), and with 0. It can be called before or after `SessionStore<Store>()`, since the builder checks both orders.

- **The store.** A store with `keepsLastSeen` true has `GetLastSeen(session)` and `SetLastSeen(session, timeMs)`, with the clock of the broker in milliseconds (`BrokerSessionStore.h`, rule 18). The broker sets the time at `Create`, at each resume, and at each close of a Clean Session 0 connection. It is not set without `SessionExpiry()`, so the store is never given a time that it does not need.
- **The rule.** A session is expired when it is offline, that is, no connected client holds its identifier, and `now - lastSeen` is at least `disconnectedMs`. The difference is the wrap-safe check of `Ticks.h`, so the clock may wrap past 2^32 while a session waits. A session that is connected never expires, and a session that is not expired is never evicted.
- **Create on a full store.** When `Create` finds the store full, the broker discards every expired session first, and then tries `Create` once more. Without expiry, or with no expired session, the answer is CONNACK 0x03 as before.
- **The scan.** In `Poll`, the broker discards every expired session at most once per interval. The interval is a quarter of `disconnectedMs`, and at least one second. The scan walks the store once for each session it discards, since a walk may not change the store, so its cost is bounded by the interval. Each discard is counted in `sessionsExpired`.
- **A resume of an expired session.** A stored session that has expired but is not yet discarded is discarded by the CONNECT that finds it, so that CONNECT is a new session with Session Present 0.
- **A reboot.** A store that survives a reboot keeps the times too. The clock of the broker starts again at a reboot, so the application sets the times after boot, for each session, with `SetLastSeen` through `GetSessionStore()`, and with the time it chooses.
- **What it bounds.** With an authenticator, the number of sessions is bounded by the credentials, since `StaticCredentials` binds each one to a Client Identifier. Without one, any client can fill the store with identifiers, and the store stays full until the sessions expire. Without expiry, a full store stays full until the application discards sessions.

```cpp
#include <Adapter/SocketListenerAdapter.h>
#include <Protocols/Network/Mqtt/Broker.h>
#include <Protocols/Network/Mqtt/BrokerBuilder.h>
#include <Protocols/Network/Mqtt/MemoryBrokerSessionStore.h>
#include <Protocols/Network/Mqtt/SocketListener.h>
#include <System/System.h>
#include <Utilities/DataTypes.h>


// The clock of the broker, in milliseconds.
inline uint32 ExpiryMs() {
	return static_cast<uint32>(System::GetMs());
}


// Four sessions, each with up to eight subscriptions of 32 bytes, and a store that keeps the last-seen times. A session that is offline for ten
// minutes is discarded, and when the store is full, the expired sessions go first.
using ExpiringBroker = Mqtt::Broker<+[] {
	return Mqtt::BrokerBuilder()
		.Listener<Mqtt::SocketListener<>>()
		.Clock<&ExpiryMs>()
		.MaxClients(4U)
		.Subscriptions(8U, 32U)
		.SessionStore<Mqtt::MemoryBrokerSessionStore<4U, 8U, 32U, 2U, 23U, 8U, 512U, true>>()
		.SessionExpiry(600000U);
}>;
```

The statistic `sessionsExpired` counts the discards of the expiry. It is in `Statistics` only with `SessionExpiry()`, so a broker without it has the same size as before.

**The EBDB store** is `EbdbBrokerSessionStore<Sessions, SubscriptionsPerSession, MaxFilterLength, InboundPerSession, MaxClientIdentifierLength, MessagesPerSession, MessageBytesPerSession, KeepsLastSeen>` (`EbdbBrokerSessionStore.h`). It takes the same capacities as the RAM store, and it keeps the sessions in an EBDB tree (`Utilities/Database/EBDB`), so a Clean Session 0 client resumes after a reboot with its subscriptions and its queued messages, and a QoS 2 message that waits for its PUBCOMP is sent again as a PUBREL. The header includes EBDB, so only a program that names the store in `SessionStore<Store>()` compiles it, and the MQTT headers do not include EBDB.

- **The RAM mirror and the write-through.** The store holds a `MemoryBrokerSessionStore` with the same capacities, and serves every read from it, so the rules of `BrokerSessionStore.h` hold for the mirror. Each change is also written to the tree in one batch before the call returns: a session's create and discard, each subscription, held identifier and message, each state change, and each last-seen time when `KeepsLastSeen` is true.
- **`Load()` before the broker starts.** Build the store on the database, call `Load()`, and then pass `std::move(store)` to the broker's constructor. The broker keeps the moved store for its life. A tree that does not exist yet is an empty store. Before a `Load` that succeeds, every change is refused with `noInit`, so the store never writes over a tree it has not read. A broker built with a store of its own is the constructor `Broker(listener, std::move(store))`, and the constructor `Broker(listener)` needs a store that the builder can default-construct, as before.
- **`GetPersistenceStatus()`.** The application reads it through the broker: `broker.GetSessionStore().GetPersistenceStatus()`, for example after each `Poll`. The `void` members cannot report a failed write, so a failure sets the status, which keeps the status of the first failed write until the next `Load()`. `Create`, `AddSubscription`, `HoldInbound` and `AddMessage` return their error, and they remove what they added from RAM. `MarkMessageSent` keeps its state in RAM and returns the error, so after a reboot the message is queued and it is sent again with a fresh identifier. The RAM state stays correct for this boot.
- **The last-seen time after a reboot.** The broker's clock starts again at a reboot, so the times in the store are from the last run. The application sets them after `Load()` and before `Poll()`: it calls `SetLastSeen(session, now)` for each session through `GetSessionStore()`, with the time it chooses. Each call is written too, so the new time is kept. The example below does this.
- **The record layout (format version 1).** Keys are bytes, and integers are big-endian. Each key starts with its type, then the length of the Client Identifier (1 byte), then the identifier. Key `0x00` is the format version, 1. Key `0x01` is a session, with the last-seen time (4 bytes) when `KeepsLastSeen` is true. Key `0x02` followed by a filter is a subscription, with the granted QoS as its value. Key `0x03` followed by a 2-byte Packet Identifier is a held QoS 2 identifier, with an empty value. Key `0x04` followed by a 4-byte sequence number is a message: its state, its Packet Identifier, its QoS, its RETAIN flag, the length of its topic, the topic and the payload. The sequence numbers keep the order of the messages, as section 4.6 needs.
- **The limits.** `Config::maximumKeyBytes` is the longest key the store may write. A Create, a subscription, a held identifier or a message whose key is longer returns `outOfRange` on add, and nothing is written. A key is 2 bytes, plus the identifier, plus the filter (a subscription), the Packet Identifier (2 bytes, a held identifier) or the sequence number (4 bytes, a message). With 23-byte identifiers and 32-byte filters, a key is 57 bytes at most, so the example's limit is 64. `Config::maximumValueBytes` must reach `7 + MessageBytesPerSession`, and a message whose record is longer returns `outOfRange`. The cursor workspace is `2 * Config::maximumKeyBytes` bytes. The sequence numbers are 32 bits for the whole tree, and after 2^32 - 1 messages `AddMessage` returns `filled`.
- **The flash cost.** Each change is one batch and one commit. A subscription, its replacement or its removal costs one batch each, so does a held QoS 2 identifier and its release at the PUBREL. A queued message costs one batch, and so does each state change (its sent state, its PUBREC) and each acknowledgement, which removes the message. A session's create and its discard cost one batch each, and a discard deletes all the rows of the session in that batch. With `SessionExpiry()` and `KeepsLastSeen`, the broker also writes the last-seen time at each create, each resume and each close of a Clean Session 0 connection, one batch each. `Load()` reads the tree and writes nothing.
- **The subscriptions after a reboot.** The store keeps each subscription with its granted QoS, and the layout keeps no order for them. So after a reboot the subscriptions come back in the order of their filters, not of their first SUBSCRIBE. The broker's routing gives the same result for either order, since it sends each message once at the highest grant.

```cpp
#include <Adapter/SocketListenerAdapter.h>
#include <Protocols/Network/Mqtt/Broker.h>
#include <Protocols/Network/Mqtt/BrokerBuilder.h>
#include <Protocols/Network/Mqtt/EbdbBrokerSessionStore.h>
#include <Protocols/Network/Mqtt/SocketListener.h>
#include <System/System.h>
#include <Utilities/Database/EBDB/Config.h>
#include <Utilities/Database/EBDB/Database.h>
#include <Utilities/DataTypes.h>
#include <Utilities/FileSystem/Contract/IFileSystem.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <span>
#include <string_view>
#include <utility>


// The clock of the broker, in milliseconds. System::GetMs() counts 64 bits, and the broker takes the low 32.
inline uint32 BrokerMs() {
	return static_cast<uint32>(System::GetMs());
}


// The store of the sessions: four sessions, each with eight subscriptions of up to 32 bytes, four held QoS 2 identifiers, identifiers of up to 23 bytes,
// and eight messages of up to 64 bytes together, with the last-seen times.
using PersistentBrokerStore = Mqtt::EbdbBrokerSessionStore<4U, 8U, 32U, 4U, 23U, 8U, 64U, true>;


// A broker with a window of four messages in flight per client, whose sessions expire after ten minutes offline and survive a reboot.
using PersistentBroker = Mqtt::Broker<+[] {
	return Mqtt::BrokerBuilder()
		.Listener<Mqtt::SocketListener<>>()
		.Clock<&BrokerMs>()
		.MaxClients(4U)
		.Subscriptions(8U, 32U)
		.QualityOfService(Mqtt::QualityOfService::ExactlyOnce, 4U)
		.SessionStore<PersistentBrokerStore>()
		.SessionExpiry(600000U);
}>;


// The database's configuration. Its maximumKeyBytes reaches the longest key of the store (57 bytes), and its maximumValueBytes the longest record (71 bytes).
inline EBDB::Config PersistentConfig() {
	EBDB::Config config;
	config.maximumKeyBytes = 64U;
	config.maximumValueBytes = 256U;
	return config;
}


// Opens the database, or creates it on the first boot.
inline Result<EBDB::Database> OpenOrCreate(IFileSystem& fileSystem, std::span<uint8> arena) {
	const EBDB::Config config = PersistentConfig();
	Result<EBDB::Database> opened = EBDB::Database::Open(fileSystem, "MQTT", config, arena);
	if (opened.IsOk() || opened.Error() != ResultStatus::noSuchFileOrDirectory) {
		return opened;
	}

	return EBDB::Database::Create(fileSystem, "MQTT", config, 0x4D515442U, arena);
}


// Loads the sessions and serves the clients. After a reboot the broker's clock starts again, so each loaded session gets the time now, through GetSessionStore().
ResultStatus RunPersistentBroker(IFileSystem& fileSystem, std::span<uint8> arena, std::span<uint8> workspace, SocketListenerAdapter& adapter) {
	Result<EBDB::Database> database = OpenOrCreate(fileSystem, arena);
	if (!database.IsOk()) {
		return database.Error();
	}

	PersistentBrokerStore store(database.Value(), "sessions", workspace);
	const ResultStatus loaded = store.Load();
	if (loaded != ResultStatus::ok) {
		return loaded;
	}

	Mqtt::SocketListener<> listener(adapter);
	PersistentBroker broker(listener, std::move(store));
	const uint32 now = BrokerMs();
	broker.GetSessionStore().ForEachSession([&broker, now](std::size_t session, std::string_view) {
		broker.GetSessionStore().SetLastSeen(session, now);
	});

	while (true) {
		const ResultStatus polled = broker.Poll(1000U);
		if (polled != ResultStatus::ok) {
			static_cast<void>(broker.Close());
			return polled;
		}
	}
}
```

The application owns the adapter and the workspace, and both must outlive the broker. The workspace is `2 * maximumKeyBytes` bytes, from `database.CursorWorkspaceBytes()`, and the arena is `EBDB::Database::RequiredArenaBytes(config)` bytes, aligned for 16 bytes. Check `broker.GetSessionStore().GetPersistenceStatus()` after each `Poll` before a shutdown, as the client does.

## The Application Side

**While connected.** The pool is still the routing source. The store mirrors it for a Clean Session 0 client: a SUBSCRIBE grant is added to the stored session, and an UNSUBSCRIBE removes the filter there. A store that refuses a grant gives that filter 0x80, and removes it from the pool and from the store, so the two agree. A QoS 2 identifier is held in the store as the slot takes it, and released at its PUBREL. A store that is full for a held identifier closes the connection, counted in `closedByInboundFull`, before anything is routed.

**Close.** A Clean Session 0 connection frees its pool entries as at any close, and its stored session stays (MQTT-3.1.2-4). A Clean Session 1 connection stores nothing. A DISCONNECT and a takeover are not errors, and the session behaves as in the table above.

**Statistics.** With a store that keeps sessions: `sessionsResumed`, `sessionsCreated`, `sessionsDiscarded` and `sessionsRefused`, as the comment of `Broker.h` gives them.

**The application** reaches the store with `GetSessionStore()`, for example to persist it. It changes the store only while no Clean Session 0 connection is up, since the broker's mirror of a connected client is not updated by such a change.

**The messages of a session.** With the QoS 1 module and a store that keeps sessions, a Clean Session 0 client's messages at QoS 1 and QoS 2 are kept in its session, with a copy of the topic and the payload (MQTT 3.1.1 sections 3.1.2.4, 4.3.2, 4.3.3 and 4.4). The rules are numbered in `BrokerSessionStore.h`, from 10 to 17.

- **Online.** A message routed to an attached Clean Session 0 connection at QoS 1 or QoS 2 is first stored as queued. If the window has room it is sent at once, and the store marks it sent with its identifier. If not, it waits in the store, in its order, and it is not dropped. A PUBACK or a PUBCOMP removes the message and sends the next queued one. A PUBREC sets it to `awaitingComplete`. This replaces the window's "skip and count" rule for these sessions only. A Clean Session 1 connection keeps that rule.
- **Offline.** A message is routed to each stored session with no connected client that holds its identifier, using the highest grant of its matching subscriptions. The message goes at the lower of its QoS and that grant (MQTT-3.3.5-1). At QoS 1 or QoS 2 it is queued. At QoS 0 it is not stored: the spec's rule that a server may store QoS 0 messages for an offline client (MQTT 3.1.2.4) is not used. A will is routed the same way, so a will to an offline session is queued.
- **A full store.** A session whose store has no room for the message does not get it. For an offline session the message is dropped, and for an online one it is not sent. Either way it is counted in `messagesDroppedStoreFull`. A sent message that the store does not hold could not be resent after a reconnect, which section 4.4 requires, so a message is never sent to a session without being stored first.
- **The resume.** After the CONNACK with Session Present 1, in this order:
  1. The stored messages that are not queued become the window of the connection, with their identifiers, so that new identifiers skip them (section 2.3.1).
  2. The messages are walked in their order. Each one that is `awaitingAcknowledge` or `awaitingReceived` is sent as a PUBLISH with DUP 1, the same identifier and the same QoS (MQTT-4.4.0-1, MQTT-3.3.1-1). Each one that is `awaitingComplete` is sent as a PUBREL. Each resend is counted in `messagesResent`.
  3. The queued messages are sent as new PUBLISH packets with fresh identifiers, until the window is full. The rest drain on the next PUBACK or PUBCOMP.

  A store that holds more messages in flight than the window has room for is refused with CONNACK 0x03, and the session is kept as it was. This happens only when the build has changed between boots, with a smaller window than the store was written with. A write that fails during the resend closes the connection, and the store keeps every message.
- **Clean Session 1.** A CONNECT with Clean Session 1 discards the stored session with its messages (MQTT-3.1.2-6).
- **The cost.** The offline routing checks each stored session once for each message routed, and walks its subscriptions. The cost is the number of stored sessions times the number of subscriptions, per routed message. A store with few sessions costs little. A session without a store costs nothing, since the broker never calls the store.

Until part B, a QoS 1 or QoS 2 message in flight was forgotten when its connection closed. Now a Clean Session 0 client keeps it, and the resend is the one of section 4.4.

**Example.** A broker that keeps the sessions of its Clean Session 0 clients, and a check that a client has one:

```cpp
#include <Adapter/SocketListenerAdapter.h>
#include <Protocols/Network/Mqtt/Broker.h>
#include <Protocols/Network/Mqtt/BrokerBuilder.h>
#include <Protocols/Network/Mqtt/MemoryBrokerSessionStore.h>
#include <Protocols/Network/Mqtt/SocketListener.h>
#include <System/System.h>
#include <Utilities/DataTypes.h>
#include <string_view>


// The clock of the broker, in milliseconds, as in the example above.
inline uint32 SessionMs() {
	return static_cast<uint32>(System::GetMs());
}


// Four sessions, each with up to eight subscriptions of 32 bytes and two held QoS 2 identifiers.
using Broker = Mqtt::Broker<+[] {
	return Mqtt::BrokerBuilder()
		.Listener<Mqtt::SocketListener<>>()
		.Clock<&SessionMs>()
		.MaxClients(4U)
		.Subscriptions(8U, 32U)
		.QualityOfService(Mqtt::QualityOfService::ExactlyOnce, 2U)
		.SessionStore<Mqtt::MemoryBrokerSessionStore<4U, 8U, 32U, 2U>>();
}>;


// Whether the client has a stored session, which a Clean Session 0 client keeps across its connections.
inline bool HasStoredSession(Broker& broker, std::string_view clientIdentifier) {
	return broker.GetSessionStore().Find(clientIdentifier).has_value();
}
```

## The Application Side

**SetMessageHandler.** `SetMessageHandler(handler)` sets the handler that sees every PUBLISH a client sends. The handler is a `Callback::Function<void(const Broker::Message&)>`, with the same rules as the client's handlers: a function, or a lambda that captures no object that owns a resource. The handler is called after the PUBLISH is accepted and its PUBACK is written, and before the message is routed. An empty handler sees nothing.

**Broker::Message** has these fields:

| Field | Meaning |
|-------|---------|
| `topic` | The Topic Name, as a view into the publisher's receive buffer. |
| `payload` | The payload, as a span of the same buffer. |
| `quality` | The QoS of the PUBLISH that the client sent. |
| `retain` | The RETAIN flag that the client sent. |
| `clientIdentifier` | The Client Identifier of the publisher. |

The views are valid only during the call. A handler that needs a message later copies its bytes.

**Publish** `(topic, payload, retain = false)` sends a message from the application to every client with a matching subscription. It is sent at QoS 0 with RETAIN 0, and it is routed like a message from a client. **Publish** `(topic, payload, options)` does the same with a `Mqtt::PublishOptions`, whose `quality` and `retain` fields set the QoS and the RETAIN flag. A quality above the built QoS returns `notSupported`, and nothing is sent ([Quality of Service](#quality-of-service)). The topic must be a Topic Name, and the whole packet must fit in `MaxPacketSize`. `Publish` returns `invalidData` for a topic that is not a Topic Name, and `outOfRange` for a packet that is too large. A subscriber whose write fails is closed, and the other subscribers still get the message, so the result is `ok` then. With `retain` set and a store built in, the message is also kept as the retained message of its topic, as [Retained Messages](#retained-messages) describes.

**Inside the handler.** While the handler runs, the broker is in dispatch:

| Call from a handler | Result |
|---------------------|--------|
| `Publish` | Allowed. Its message is routed first, and the inbound message is routed after the handler returns. |
| `SetMessageHandler` | Allowed. |
| `Poll`, `Close` | `busy`. Nothing is closed and nothing is read. A `Poll` would read the publisher's held packet, and a `Close` would free the slot whose buffer the message is in. Both are allowed again after the handler. |

## Statistics

`GetStatistics()` returns a copy of the counts. Each outcome is counted once:

| Counter | Counts |
|---------|--------|
| `accepted` | A CONNECT that got CONNACK 0x00. |
| `refused` | A CONNECT that got a non-zero CONNACK, and was closed. |
| `closedByProtocolError` | A protocol violation, a malformed or oversize packet, a PUBACK that is not in flight, or a packet that the broker does not take. |
| `closedByTimeout` | The connect timeout, or the keep-alive timeout. |
| `closedByPeer` | The peer closed the connection. |
| `closedByTransportError` | A read error other than the above, or a write that failed or timed out. |
| `closedByQualityOfServiceTwo` | A PUBLISH at QoS 2, when the QoS 2 module is not built. With the module it stays at 0. |
| `messagesReceived` | A PUBLISH from a client that was accepted, and routed. |
| `messagesDelivered` | One message written in full to one subscriber. The publisher counts too, when it matches. |
| `subscribeRefusals` | One Topic Filter of a SUBSCRIBE that got 0x80. |

With `Subscriptions()` and a `perClient` above 0, the broker also counts the refusals of the cap. Without it, this counter does not exist:

| Counter | Counts |
|---------|--------|
| `subscribeCapRefusals` | One Topic Filter of a SUBSCRIBE that got 0x80 because its client was at the per-client cap. It is not in `subscribeRefusals`. |

With a store built in, the broker also counts the retained messages. Without one, these five counters do not exist, and the broker is the same size as before the module:

| Counter | Counts |
|---------|--------|
| `retainedStored` | A retained message that the store kept, new or replacing an older one. |
| `retainedDeleted` | A retained message that an empty payload removed. |
| `retainedStoreMisses` | A retained message that the store refused. The message is still routed. |
| `retainedSent` | A retained message written in full to a subscriber. |
| `retainedSkipped` | A stored message whose packet is larger than `MaxPacketSize`, so it was not sent. |

With `Will()`, the broker also counts the wills. Without it, these three counters do not exist:

| Counter | Counts |
|---------|--------|
| `willsPublished` | A will that was published. |
| `willsDiscarded` | A will that a DISCONNECT discarded. |
| `willsRefused` | A CONNECT whose will was too large, answered with CONNACK 0x03. It is also in `refused`. |

With `Authenticator<T>()`, the broker also counts the refusals of the authenticator. Without it, this counter does not exist:

| Counter | Counts |
|---------|--------|
| `authenticationRefusals` | A CONNECT that the authenticator refused, answered with CONNACK 0x04 or 0x05. It is also in `refused`. |

With `Authorizer<T>()`, the broker also counts the three outcomes of the authorizer. Without it, these three counters do not exist:

| Counter | Counts |
|---------|--------|
| `subscribePolicyRefusals` | One Topic Filter of a SUBSCRIBE that the authorizer refused, with 0x80. It is not in `subscribeRefusals`. |
| `publishPolicyDrops` | A PUBLISH from a client that the authorizer refused. It is acknowledged and dropped, and it is not in `messagesReceived`. |
| `willPolicyRefusals` | A CONNECT whose will topic the authorizer refused, answered with CONNACK 0x05. It is also in `refused`. |

With `QualityOfService(AtLeastOnce)`, the broker also counts the QoS 1 module. Without it, these three counters do not exist:

| Counter | Counts |
|---------|--------|
| `messagesSentAtQualityOne` | A PUBLISH written in full at QoS 1 to a subscriber, forwarded, retained or a will. It is also in `messagesDelivered` or `retainedSent`. |
| `acknowledgementsReceived` | A PUBACK that freed an identifier in flight. |
| `messagesWindowFull` | A message not sent to a subscriber whose window was full. It is not in `messagesDelivered`. |

With `QualityOfService(ExactlyOnce)`, the broker also counts the QoS 2 module. Without it, these five counters do not exist:

| Counter | Counts |
|---------|--------|
| `messagesSentAtQualityTwo` | A PUBLISH written in full at QoS 2 to a subscriber, forwarded, retained or a will. It is also in `messagesDelivered` or `retainedSent`. |
| `pubcompsReceived` | A PUBCOMP that freed an identifier in flight. |
| `messagesAcceptedAtQualityTwo` | A QoS 2 PUBLISH from a client whose identifier was new, accepted and routed. It is also in `messagesReceived`. |
| `duplicatesNotRouted` | A QoS 2 PUBLISH from a client whose identifier was in the inbound table. It is answered with PUBREC, and not routed. |
| `closedByInboundFull` | A connection closed because its inbound table was full. No other close counter includes it. |

With a store that keeps sessions, the broker also counts the sessions and the messages. Without one, these seven counters do not exist:

| Counter | Counts |
|---------|--------|
| `sessionsResumed` | A Clean Session 0 CONNECT whose stored session was restored, with Session Present 1. |
| `sessionsCreated` | A Clean Session 0 CONNECT that created an empty session. |
| `sessionsDiscarded` | A stored session that a Clean Session 1 CONNECT discarded. |
| `sessionsRefused` | A CONNECT whose stored session could not be restored or created, answered with CONNACK 0x03. It is also in `refused`. |
| `sessionsExpired` | A session that `SessionExpiry()` discarded, because it was offline and idle for the expiry time. Only with `SessionExpiry()`. |
| `messagesQueuedOffline` | A message queued for an offline session. |
| `messagesResent` | A PUBLISH resent after a reconnect with DUP 1 (a PUBREL resent is not counted). |
| `messagesDroppedStoreFull` | A message that a session's full store refused: dropped for an offline session, and not sent to an online one. |

A DISCONNECT, the takeover of a duplicate identifier and `Close()` are not errors, and they are not counted, except that a DISCONNECT counts `willsDiscarded` when it discards a will. A message from the application is not counted in `messagesReceived`, but each subscriber it reaches is counted in `messagesDelivered`. A will is not counted in `messagesReceived` either, but each subscriber that gets it is counted in `messagesDelivered`.

## A Complete Example

The example serves clients over TCP on port 1883. The adapter is the port's listener adapter, and the application owns it. The handler reacts to a setpoint topic, and the loop publishes one reading and then polls. The clock is a function the application writes, and it reads the system's millisecond count in the same way as the [client's example](Client.md#a-complete-example).

```cpp
#include <Adapter/SocketListenerAdapter.h>
#include <Protocols/Network/Mqtt/Broker.h>
#include <Protocols/Network/Mqtt/BrokerBuilder.h>
#include <Protocols/Network/Mqtt/SocketListener.h>
#include <System/System.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <span>


// The clock of the broker, in milliseconds. System::GetMs() counts 64 bits, and the broker takes the low 32. The low 32 bits wrap about
// every 49 days, and the broker's differences are wrap-safe.
inline uint32 MonotonicMs() {
	return static_cast<uint32>(System::GetMs());
}


// The application's handling of a setpoint. Its definition belongs to the application.
void ApplySetpoint(uint8 value);


using Broker = Mqtt::Broker<+[] {
	return Mqtt::BrokerBuilder()
		.Listener<Mqtt::SocketListener<>>()
		.Clock<&MonotonicMs>()
		.MaxClients(4U)
		.Subscriptions(4U, 32U);
}>;


// Binds the port, serves the clients, and publishes one reading per loop. It returns the first error, after the broker is closed.
ResultStatus RunSensorBroker(SocketListenerAdapter& adapter) {
	SocketListenerAdapter::Parameters parameters;
	parameters.port = 1883U;
	ResultStatus status = adapter.SetParameters(parameters);
	if (status != ResultStatus::ok) {
		return status;
	}

	Mqtt::SocketListener<> listener(adapter);
	Broker broker(listener);

	// The handler captures nothing. Its message views are valid only during the call.
	broker.SetMessageHandler([](const Broker::Message& message) {
		if (message.topic == "sensor/kitchen/setpoint" && !message.payload.empty()) {
			ApplySetpoint(message.payload[0]);
		}
	});

	const std::array<uint8, 2> reading{ 0x32U, 0x31U };
	while (true) {
		status = broker.Publish("sensor/kitchen/temp", std::span<const uint8>(reading));
		if (status == ResultStatus::ok) {
			status = broker.Poll(1000U);
		}

		if (status != ResultStatus::ok) {
			static_cast<void>(broker.Close());
			return status;
		}
	}
}
```

The handler does the reaction, and the application's `Publish` sends the reading. `Poll` waits up to 1000 ms per call, so the loop needs no sleep. Code that the library ships and that must run with or without an RTOS sleeps with `System::DelayMs`. RTOS-only code sleeps with `OS::RTOS::Sleep`, and never with `vTaskDelay`.

## What Comes Next

The broker core is the first part of issue #163. These are the later modules, in the order of the issue's stages. Each one is added through a builder method, and a module that is not chosen is not built:

- The session store of a stored session's messages is done: the offline queue of a Clean Session 0 client, the copies of the payloads, and the resend of section 4.4 across a reconnect ([Sessions](#sessions)). Within one connection, a message in flight of a connection without a stored session is not sent again, as [Quality of Service](#quality-of-service) describes.
- The restore check of the stored filters, with the authorizer, and the session expiry are done ([Sessions](#sessions)). The expiry is in the builder, and it needs a store that keeps the last-seen times.
- A store of the sessions in flash, which a user writes against `BrokerSessionStore.h`, and the persistence of the store across a reboot. Its messages take the same member rules as the RAM store. Its last-seen times are kept across a reboot too (rule 18), and the application sets them again after the boot, since the clock starts over.
- MQTT 5.0 clients, and shared subscriptions.
- `$SYS` statistics and a WebSocket listener.
