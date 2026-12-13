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
- MQTT 5.0 parts 1a and 1b, in issue #162: the property codec, the reason codes, the CONNECT, CONNACK, DISCONNECT and AUTH packets, and the PUBLISH, its four acknowledgements, SUBSCRIBE, SUBACK, UNSUBSCRIBE and UNSUBACK, in `Version5/`. [Packets](Packets.md#version-50) describes them.

What comes next:

- The rest of the client, in issue #162: the client's use of MQTT 5.0, which the packets of part 1b now allow. [Client](Client.md) lists it. The EBDB session store, which keeps the session across a reboot, is done ([Session Store](Client.md#session-store)).
- The rest of the broker, in issue #163: part B of the session store (the offline queue, the payload copies and the resend of section 4.4), MQTT 5.0 clients and shared subscriptions, `$SYS` statistics, and a WebSocket listener. The EBDB session store, which keeps the sessions across a reboot, is done ([Sessions](Broker.md#sessions)). [Broker](Broker.md) lists them.

The MQTT 3.1.1 packets still refuse `Version5` with `notSupported`. The 5.0 packets are in `Version5/`, and the client and broker do not use them yet.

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
| `Version5/ReasonCode.h` | `ReasonCode`, the reason codes of MQTT 5.0 section 2.4, and `IsReasonCodeAllowed` |
| `Version5/Properties.h` | The MQTT 5.0 property codec: `PropertyReader`, `PropertyWriter`, `PropertyCursor` and `UserPropertyView` |
| `Version5/ConnectPackets.h` | The MQTT 5.0 CONNECT, CONNACK, DISCONNECT and AUTH, `WillMessage`, and the 5.0 PINGREQ and PINGRESP |
| `Version5/PublishPackets.h` | The MQTT 5.0 PUBLISH with `EncodeHead`, `PublishResponsePacket` for PUBACK, PUBREC, PUBREL and PUBCOMP, and `SubscriptionIdentifierList` |
| `Version5/SubscribePackets.h` | The MQTT 5.0 SUBSCRIBE, SUBACK, UNSUBSCRIBE and UNSUBACK, the Subscription Options, and `ParseSharedSubscriptionFilter` |
| `PublishPacket.h` | PUBLISH, and `PublishResponsePacket` for PUBACK, PUBREC, PUBREL and PUBCOMP |
| `SubscribePacket.h` | SUBSCRIBE, SUBACK, UNSUBSCRIBE, UNSUBACK and the subscription lists |
| `PacketReceiver.h` | `PacketReceiver<BufferSize>` and `Packet` |
| `ClientBuilder.h` | `ClientBuilder`, the chain that chooses the transport, the clock, the buffer sizes and the subscriptions, and `ClientSettings` |
| `SubscriptionTable.h` | The subscription slots and the pending acknowledgement of the client |
| `Client.h` | `Client<build>`, the MQTT 3.1.1 client, with its `ConnectOptions` and `Message` |
| `EbdbSessionStore.h` | `EbdbSessionStore`, the client's session store on an EBDB tree, which keeps the session across a reboot. It includes EBDB, so only a program that names it includes EBDB |
| `BrokerBuilder.h` | `BrokerBuilder`, the chain that chooses the listener, the clock, the limits and the subscriptions, and `BrokerSettings` |
| `BrokerSubscriptions.h` | The subscription pool of the broker, shared by its clients |
| `EbdbRetainedStore.h` | `EbdbRetainedStore`, the broker's retained store on an EBDB tree, which keeps the retained messages across a reboot. It includes EBDB, so only a program that names it includes EBDB |
| `BrokerSessionStore.h` | The `BrokerSessionStore` concept, the session store of the broker's Clean Session 0 clients |
| `NoBrokerSessionStore.h` | `NoBrokerSessionStore`, the default store, which keeps no session |
| `EbdbBrokerSessionStore.h` | `EbdbBrokerSessionStore`, the broker's session store on an EBDB tree, which keeps the sessions across a reboot. It includes EBDB, so only a program that names it includes EBDB |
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

## Size

A module that is off costs no code and no RAM. The size rows measure this on the real targets: each row is one program that links one
configuration, built for a Cortex-M4 (`-mcpu=cortex-m4 -mfpu=fpv4-sp-d16 -mfloat-abi=hard`) and a Cortex-M0+ (`-mcpu=cortex-m0plus`).
The compiler is `arm-none-eabi-g++ (Arm GNU Toolchain 15.2.Rel1 (Build arm-15.86)) 15.2.1 20251203`, with `-std=c++23 -mthumb -Os
-ffunction-sections -fdata-sections -fno-exceptions -fno-rtti -Wall -Wextra -Werror`, linked with `-Wl,--gc-sections --specs=nano.specs
--specs=nosys.specs`. The client's programs run over a fake transport, and the broker's over a fake listener, and each fake is a small
class with volatile reads and writes, so the MQTT code is what the table measures. The fakes and the programs are in the `.test/size/`
folder.

The core row of each kind has every module off, so it is the off build. A module's cost is the difference of two rows: the module's row
minus the core row. The text is the flash of the code and read-only data, and RAM is the data and bss of the program. Each row is its
program minus its baseline, which is the same fake with no MQTT: `BaselineClient.cpp` for the client rows and `BaselineBroker.cpp` for the
broker rows, the baselines of the fakes that the two kinds use. The baselines measure, in text and RAM, 592 and 52 bytes for the client, and
588 and 48 bytes on the M4 (600 and 48 on the M0+) for the broker.

The first table gives each row's cost over its baseline. The second gives each row's difference from its core.

| Row | M4 text | M4 RAM | M0+ text | M0+ RAM |
|---|---:|---:|---:|---:|
| Client core: connect, QoS 0 publish, keep-alive, Poll | 3397 | 576 | 3549 | 576 |
| Core + subscriptions (4 entries, filter length 32) | 5865 | 792 | 6025 | 792 |
| Core + QoS 1 | 4389 | 596 | 4577 | 596 |
| Core + QoS 2 | 5109 | 608 | 5233 | 608 |
| Core + QoS 1 + MemorySessionStore | 5080 | 1180 | 5376 | 1180 |
| Core + reconnect | 3788 | 672 | 3932 | 672 |
| Everything on (subscriptions, QoS 2, MemorySessionStore, reconnect) | 8972 | 1492 | 9320 | 1492 |
| MQTT 5.0 client core: connect, QoS 0 publish, keep-alive, Poll | 10748 | 676 | 11148 | 676 |
| MQTT 5.0 client everything on (subscriptions, QoS 2 with publish properties, MemorySessionStore, reconnect) | 18804 | 1768 | 19688 | 1768 |
| MQTT 5.0 client core with TopicAliases(4, 4): the CONNECT carries Topic Alias Maximum, and the QoS 0 publish takes its aliases | 11244 | 1256 | 11688 | 1256 |
| Broker core: 4 clients, pool of 16, QoS 0 | 6167 | 2864 | 6679 | 2864 |
| Core + retained (MemoryRetainedStore) | 6995 | 3320 | 7515 | 3320 |
| Core + will | 6631 | 3692 | 7199 | 3692 |
| Core + QoS 1 | 6615 | 2940 | 7147 | 2940 |
| Core + QoS 2 | 7367 | 3008 | 7939 | 3008 |
| Core + StaticCredentials + TopicPrefixAuthorizer | 6772 | 2880 | 7264 | 2880 |
| Core + MemoryBrokerSessionStore | 7383 | 6316 | 7971 | 6316 |
| Core + session store + SessionExpiry | 7879 | 6340 | 8471 | 6340 |
| Core + per-client cap with GuaranteeRestore() | 6215 | 2868 | 6735 | 2868 |
| Everything on (retained, will, QoS 2, authorization, session store with expiry, cap) | 13680 | 7788 | 14528 | 7788 |

Difference of each row from its core, in bytes:

| Row | Core | M4 text | M4 RAM | M0+ text | M0+ RAM |
|---|---|---:|---:|---:|---:|
| Subscriptions | Client core | +2468 | +216 | +2476 | +216 |
| QoS 1 | Client core | +992 | +20 | +1028 | +20 |
| QoS 2 | Client core | +1712 | +32 | +1684 | +32 |
| MemorySessionStore, over QoS 1 | Core + QoS 1 | +691 | +584 | +799 | +584 |
| Reconnect | Client core | +391 | +96 | +383 | +96 |
| Everything on | Client core | +5575 | +916 | +5771 | +916 |
| Retained | Broker core | +828 | +456 | +836 | +456 |
| Will | Broker core | +464 | +828 | +520 | +828 |
| QoS 1 | Broker core | +448 | +76 | +468 | +76 |
| QoS 2 | Broker core | +1200 | +144 | +1260 | +144 |
| StaticCredentials and TopicPrefixAuthorizer | Broker core | +605 | +16 | +585 | +16 |
| MemoryBrokerSessionStore | Broker core | +1216 | +3452 | +1292 | +3452 |
| SessionExpiry, over the session store | Core + MemoryBrokerSessionStore | +496 | +24 | +500 | +24 |
| Per-client cap with GuaranteeRestore() | Broker core | +48 | +4 | +56 | +4 |
| Everything on | Broker core | +7513 | +4924 | +7849 | +4924 |

The everything-on rows are not a plain sum of their modules. On the client, the modules measured on their own (subscriptions 2468, QoS 2
1712, the store over QoS 1 691, reconnect 391) add to 5262 bytes of text, and the everything-on row is 5575 above the core, so 313 bytes are
an interaction of the modules. On the broker, the separately measured text deltas (retained 828, will 464, QoS 2 1200, authorization 605,
the session store with its expiry 1712, the cap 48) add to 4857 bytes, and the everything-on row is 7513, so 2656 bytes are an interaction.
The RAM of the broker is additive: the separate RAM deltas add to 4924 bytes, the everything-on RAM. The client's everything row is measured
with the store over QoS 2 rather than QoS 1, so its store term is not measured on its own.

The table comes from the size rows in `.test/size/`, run by `./test.cmd Mqtt -L size -V`. Each row's limit is its measured cost, so a row that
grows fails the test.

## Tests

`./test.cmd Mqtt` builds and runs the host tests of the `.test` folder. None of them needs a socket or a device. The same run compiles the blocks of these pages with the wiki snippet check.

- `TestData.cpp`: the integers, the Variable Byte Integer table, the UTF-8 rules and the `Writer` and `Reader` at every length.
- `TestTopic.cpp`: the Topic Name and Topic Filter rules and the matcher, with the examples of the spec.
- `TestTransport.cpp` and `TestListener.cpp`: the concepts, and the socket wrappers over scripted sockets.
- `TestPacket.cpp`, `TestConnectPacket.cpp`, `TestPublishPacket.cpp` and `TestSubscribePacket.cpp`: the byte-exact encodings, the round trips, and each rule of the packets.
- `TestVersion5Properties.cpp` and `TestVersion5ConnectPackets.cpp`: the MQTT 5.0 property codec and the 5.0 connection packets, byte for byte, with each rule and its status.
- `TestVersion5PublishPackets.cpp` and `TestVersion5SubscribePackets.cpp`: the MQTT 5.0 PUBLISH, its four acknowledgements, SUBSCRIBE, SUBACK, UNSUBSCRIBE and UNSUBACK, byte for byte, with each rule, each option bit, the shared subscription filter and its status.
- `TestPacketReceiver.cpp`: the receiver with the packet split at every byte, the size limit and the busy rule.
- `TestClient.cpp` and `TestClientSubscribe.cpp`: the client core and its subscriptions, over a fake transport and a fake clock.
- `TestBroker.cpp` and `TestBrokerRoute.cpp`: the broker core and its routing, over a fake listener and a fake clock.
