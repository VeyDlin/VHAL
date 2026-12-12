# MQTT

The MQTT part of VHAL: an MQTT client and an MQTT broker (server), both in `Common/Protocols/Network/Mqtt/`, in namespace `Mqtt`. The protocol version is MQTT 3.1.1 now. MQTT 5.0 comes later.

The client and the broker are not written yet. The folder holds the code that both of them use: the packets, the topic rules, the transport and listener interfaces with their socket wrappers, and the receiver that turns a byte stream into whole packets.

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

What comes next:

- The client, in issue #162. Its stages are the core at QoS 0 with keep-alive, QoS 1 and QoS 2, the session store with session resume and will, reconnect, MQTT 5.0, a WebSocket transport and an EBDB session store. The size rows come last.
- The broker, in issue #163. Its stages are the broker core at QoS 0, QoS 1 and QoS 2, retained messages and will, persistent sessions, the authentication and authorization hooks, MQTT 5.0 clients and shared subscriptions, `$SYS` statistics, a WebSocket listener and an EBDB session store.

Until MQTT 5.0 lands, every packet method refuses `Version5` with `notSupported`.

## Files

| File | Holds |
|------|-------|
| `Data.h` | `Writer` and `Reader` for the MQTT data types, `RemainingLengthDecoder` and `IsValidString` |
| `Topic.h` | `Topic::IsValidName`, `Topic::IsValidFilter` and `Topic::Matches` |
| `Transport.h` | The `Connection` and `Transport` concepts |
| `SocketTransport.h` | `SocketTransport`, a `Transport` over a `SocketAdapter` |
| `Listener.h` | The `Listener` concept |
| `SocketListener.h` | `SocketListener`, a `Listener` over a `SocketListenerAdapter` |
| `Packet.h` | `ProtocolVersion`, `PacketType`, `QualityOfService` and `FixedHeader` |
| `ConnectPacket.h` | CONNECT, CONNACK, PINGREQ, PINGRESP, DISCONNECT and `Will` |
| `PublishPacket.h` | PUBLISH, and `PublishResponsePacket` for PUBACK, PUBREC, PUBREL and PUBCOMP |
| `SubscribePacket.h` | SUBSCRIBE, SUBACK, UNSUBSCRIBE, UNSUBACK and the subscription lists |
| `PacketReceiver.h` | `PacketReceiver<BufferSize>` and `Packet` |
| `.test/` | The host tests (`Test*.cpp`) and two fakes: `FakeTransport.h` and `FakeListener.h` |

## Pages

- [Transports](Transports.md): the `Connection`, `Transport` and `Listener` contracts, the two socket wrappers, and an example of a user's own transport.
- [Packets](Packets.md): `Writer`, `Reader`, the fixed header, each packet with its fields, `Encode` and `Decode`, `PacketReceiver`, the error conventions, and the topic rules.

The client and the broker will have their own pages in this folder.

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
