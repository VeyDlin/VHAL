# MQTT

The MQTT part of VHAL: an MQTT client and an MQTT broker (server), both in `Common/Protocols/Network/Mqtt/`, in namespace `Mqtt`. The protocol version is MQTT 3.1.1 now. MQTT 5.0 comes later.

The client core and the broker core are written. [Client](Client.md) and [Broker](Broker.md) describe them. The folder holds the code that both of them use: the packets, the topic rules, the transport and listener interfaces with their socket wrappers, the receiver that turns a byte stream into whole packets, and the client and the broker.

## Table of Contents

- [Rules](#rules)
- [Status](#status)
- [Files](#files)
- [Pages](#pages)
- [Tests](#tests)

## Rules

These are the owner's rules for the whole MQTT part:

- A feature beyond the core is an opt-in module. A module that is off costs no code and no RAM. The size rows in the client and broker issues measure this.
- A transport, a listener and a session store are compile-time interfaces. A type that satisfies the interface is used directly: there is no base class and no virtual call. VHAL ships wrappers for the interfaces, written as templates or inline code that the compiler can remove. A user adds a transport, a listener or a session store the same way the shipped wrappers are written.

[Transports](Transports.md) describes the transport and listener interfaces.

## Status

What exists:

- Packets for MQTT 3.1.1: CONNECT, CONNACK, PUBLISH with its four acknowledgements, SUBSCRIBE, SUBACK, UNSUBSCRIBE, UNSUBACK, PINGREQ, PINGRESP and DISCONNECT. [Packets](Packets.md) describes them.
- Topic names, topic filters and the matcher that both the client and the broker use.
- The `Transport` and `Listener` concepts, with `SocketTransport` over a `SocketAdapter` and `SocketListener` over a `SocketListenerAdapter`.
- `PacketReceiver`, which reads one whole packet at a time from a connection, without heap.
- The client core at QoS 0: CONNECT, PUBLISH, SUBSCRIBE and UNSUBSCRIBE, the keep-alive, and DISCONNECT, built with `ClientBuilder`. [Client](Client.md) describes it.
- The broker core at QoS 0, built with `BrokerBuilder`: CONNECT, SUBSCRIBE and UNSUBSCRIBE, routing, the keep-alive, and the application's handler and `Publish`. It accepts inbound QoS 1 and routes it at QoS 0. [Broker](Broker.md) describes it.

What comes next:

- The rest of the client, in issue #162: QoS 1 and QoS 2, the will, the session store with session resume, reconnect and MQTT 5.0. [Client](Client.md) lists them.
- The rest of the broker, in issue #163: part B of the session store (the offline queue, the payload copies and the resend of section 4.4), MQTT 5.0 clients and shared subscriptions, `$SYS` statistics, a WebSocket listener and an EBDB session store. [Broker](Broker.md) lists them.

Until MQTT 5.0 lands, every packet method refuses `Version5` with `notSupported`.

## Files

| File | Holds |
|------|-------|
| `Data.h` | `Writer` and `Reader` for the MQTT data types, `RemainingLengthDecoder` and `IsValidString` |
| `Topic.h` | `Topic::IsValidName`, `Topic::IsValidFilter` and `Topic::Matches` |
| `Transport.h` | The `Connection` and `Transport` concepts |
| `SocketTransport.h` | `SocketTransport`, a `Transport` over a `SocketAdapter` |
| `WebSocketTransport.h` | `WebSocketTransport`, a `Transport` over `WebSocketClient`: MQTT in WebSocket binary frames (chapter 6) |
| `Listener.h` | The `Listener` concept |
| `SocketListener.h` | `SocketListener`, a `Listener` over a `SocketListenerAdapter` |
| `Packet.h` | `ProtocolVersion`, `PacketType`, `QualityOfService` and `FixedHeader` |
| `ConnectPacket.h` | CONNECT, CONNACK, PINGREQ, PINGRESP, DISCONNECT and `Will` |
| `PublishPacket.h` | PUBLISH, and `PublishResponsePacket` for PUBACK, PUBREC, PUBREL and PUBCOMP |
| `SubscribePacket.h` | SUBSCRIBE, SUBACK, UNSUBSCRIBE, UNSUBACK and the subscription lists |
| `PacketReceiver.h` | `PacketReceiver<BufferSize>` and `Packet` |
| `ClientBuilder.h` | `ClientBuilder`, the chain that chooses the transport, the clock, the buffer sizes and the subscriptions, and `ClientSettings` |
| `SubscriptionTable.h` | The subscription slots and the pending acknowledgement of the client |
| `Client.h` | `Client<build>`, the MQTT 3.1.1 client, with its `ConnectOptions` and `Message` |
| `BrokerBuilder.h` | `BrokerBuilder`, the chain that chooses the listener, the clock, the limits and the subscriptions, and `BrokerSettings` |
| `BrokerSubscriptions.h` | The subscription pool of the broker, shared by its clients |
| `BrokerSessionStore.h` | The `BrokerSessionStore` concept, the session store of the broker's Clean Session 0 clients |
| `NoBrokerSessionStore.h` | `NoBrokerSessionStore`, the default store, which keeps no session |
| `MemoryBrokerSessionStore.h` | `MemoryBrokerSessionStore`, the RAM session store with fixed arrays |
| `Broker.h` | `Broker<build>`, the MQTT 3.1.1 broker, with its `Statistics` and `Message` |
| `.test/` | The host tests (`Test*.cpp`) and two fakes: `FakeTransport.h` and `FakeListener.h` |

## Pages

- [Transports](Transports.md): the `Connection`, `Transport` and `Listener` contracts, the two socket wrappers, and an example of a user's own transport.
- [Packets](Packets.md): `Writer`, `Reader`, the fixed header, each packet with its fields, `Encode` and `Decode`, `PacketReceiver`, the error conventions, and the topic rules.
- [Client](Client.md): the client, its `ClientBuilder` chain and the sizes it costs, connecting, publishing, subscribing, the poll loop, and a complete example.
- [Broker](Broker.md): the broker, its `BrokerBuilder` chain, `Poll`, the CONNECT rules, subscriptions, routing, the application's handler and `Publish`, the statistics, and a complete example.

Header: `#include <Protocols/Network/Mqtt/Topic.h>` and the other headers of the table above.

Every C++ block on these pages is compiled by the wiki snippet check, one translation unit per block.

```cpp
#include <Protocols/Network/Mqtt/Topic.h>

static_assert(Mqtt::Topic::Matches("sensor/+/temp", "sensor/kitchen/temp"));
static_assert(!Mqtt::Topic::Matches("sensor/+/temp", "sensor/kitchen/humidity"));
static_assert(Mqtt::Topic::Matches("sensor/#", "sensor"));
static_assert(!Mqtt::Topic::Matches("#", "$SYS/broker/clients"));
```

## Tests

`./test.cmd Mqtt` builds and runs the host tests of the `.test` folder. None of them needs a socket or a device. The same run compiles the blocks of these pages with the wiki snippet check.

- `TestData.cpp`: the integers, the Variable Byte Integer table, the UTF-8 rules and the `Writer` and `Reader` at every length.
- `TestTopic.cpp`: the Topic Name and Topic Filter rules and the matcher, with the examples of the spec.
- `TestTransport.cpp` and `TestListener.cpp`: the concepts, and the socket wrappers over scripted sockets.
- `TestPacket.cpp`, `TestConnectPacket.cpp`, `TestPublishPacket.cpp` and `TestSubscribePacket.cpp`: the byte-exact encodings, the round trips, and each rule of the packets.
- `TestPacketReceiver.cpp`: the receiver with the packet split at every byte, the size limit and the busy rule.
- `TestClient.cpp` and `TestClientSubscribe.cpp`: the client core and its subscriptions, over a fake transport and a fake clock.
- `TestBroker.cpp` and `TestBrokerRoute.cpp`: the broker core and its routing, over a fake listener and a fake clock.
