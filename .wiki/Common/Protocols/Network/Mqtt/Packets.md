# Packets

The MQTT 3.1.1 packets, the data types they are built from, the topic rules, and the receiver that reads whole packets from a connection. The client and the broker both use this code, so each rule is written once.

Header: `#include <Protocols/Network/Mqtt/Packet.h>`, with `Data.h`, `ConnectPacket.h`, `PublishPacket.h`, `SubscribePacket.h`, `PacketReceiver.h` and `Topic.h` for the other parts.

## Table of Contents

- [Overview](#overview)
- [Writer and Reader](#writer-and-reader)
- [Fixed Header and Remaining Length](#fixed-header-and-remaining-length)
- [Packet Structs](#packet-structs)
- [Views Into the Caller's Buffer](#views-into-the-callers-buffer)
- [Encode, EncodeHead and Decode](#encode-encodehead-and-decode)
- [Receiving: PacketReceiver](#receiving-packetreceiver)
- [Errors](#errors)
- [Topics](#topics)
- [Example: Encoding and Decoding a PUBLISH](#example-encoding-and-decoding-a-publish)
- [Example: Receiving a Packet](#example-receiving-a-packet)
- [Tests](#tests)

## Overview

Each packet is a struct. It has a `GetRemainingLength` method, an `Encode` method and a static `Decode` method. `Encode` writes the packet into a `Writer`, which wraps a caller's buffer. `Decode` takes the body of a packet, which is the bytes after the fixed header, and returns the struct. Nothing is allocated. A packet's fields are views into the caller's memory.

The rules of the packets are the rules of MQTT 3.1.1 sections 2 and 3. The code names the section of each rule in the comment at its check, and the tests break the rules one at a time.

Until MQTT 5.0 is added, every method that takes a `ProtocolVersion` returns `notSupported` for `Version5`. `ConnectPacket` carries its protocol level in its `version` field, and its `GetRemainingLength` and `Encode` refuse a `version` of `Version5` the same way.

## Writer and Reader

`Writer` writes MQTT data into a buffer, from its first byte on. It is built from a `std::span<uint8>`.

| Method | Writes | Refuses |
|--------|--------|---------|
| `WriteByte(value)` | One byte | `bufferOverflow` |
| `WriteTwoByteInteger(value)` | Two bytes, most significant first | `bufferOverflow` |
| `WriteFourByteInteger(value)` | Four bytes, most significant first. MQTT 5.0 only. | `bufferOverflow` |
| `WriteVariableByteInteger(value)` | The Variable Byte Integer, one to four bytes | `outOfRange` above 268435455, `bufferOverflow` |
| `WriteString(text)` | A two-byte length, then the UTF-8 characters | `invalidData` for a string that fails `IsValidString`, `bufferOverflow` |
| `WriteBinary(data)` | A two-byte length, then the bytes | `outOfRange` above 65535, `bufferOverflow` |
| `WriteBytes(data)` | The bytes, with no length | `bufferOverflow` |

Each method writes all of its bytes or none of them. A refused call leaves `GetSize()` as it was. `GetSize()` is the number of bytes written so far, and `GetFreeSize()` is the number of bytes left.

`Reader` reads MQTT data out of one complete packet, from its first byte on. It is built from a `std::span<const uint8>`.

| Method | Reads | Refuses |
|--------|-------|---------|
| `ReadByte()` | One byte | `outOfBounds` |
| `ReadTwoByteInteger()` | Two bytes | `outOfBounds` |
| `ReadFourByteInteger()` | Four bytes. MQTT 5.0 only. | `outOfBounds` |
| `ReadVariableByteInteger()` | One to four bytes | `outOfBounds` when the packet ends first, `invalidData` for a fifth byte with the top bit set |
| `ReadString()` | A `std::string_view` into the packet | `outOfBounds`, `invalidData` for a string that fails `IsValidString` |
| `ReadBinary()` | A `std::span` into the packet | `outOfBounds` |
| `ReadBytes(count)` | A `std::span` of `count` bytes | `outOfBounds` |

A read that moves past its bytes only when it succeeds. A refused read leaves `GetRemaining()` as it was.

The Variable Byte Integer rule is the one of MQTT 5.0 section 1.5.5. A longer encoding than the value needs is read as its value. The spec tells the sender to use the shortest form and does not say what a receiver does with a longer one, so the reader accepts it.

`IsValidString(text)` checks the MUST rules of MQTT 3.1.1 section 1.5.3: well-formed UTF-8, no encoding of a code point from U+D800 to U+DFFF, no U+0000, and at most 65535 bytes. The code points that the spec says SHOULD NOT appear, such as control characters, are accepted.

`RemainingLengthDecoder` reads a Variable Byte Integer one byte at a time, for bytes that arrive from a stream. `Push(byte)` returns `true` when the value is complete, `false` when it needs another byte, and `invalidData` for a fifth byte. After `true` or an error it returns an error until `Reset()`. `PacketReceiver` uses it.

## Fixed Header and Remaining Length

Every packet starts with a fixed header: the packet type and its flags in the first byte, then the Remaining Length. `FixedHeader` holds the three values, `type`, `flags` and `remainingLength`.

`PacketType` has the fourteen Control Packet types of MQTT 3.1.1, from `Connect` (1) to `Disconnect` (14). Type 15 is `Authenticate`, which MQTT 5.0 adds. Types 0 and 15 are reserved in MQTT 3.1.1.

The flags of each type must match the table of MQTT 3.1.1 section 2.2.2:

| Packet | Flags |
|--------|-------|
| CONNECT, CONNACK, PUBACK, PUBREC, PUBCOMP, SUBACK, UNSUBACK, PINGREQ, PINGRESP, DISCONNECT | `0000` |
| PUBLISH | Any: the DUP, QoS and RETAIN bits are in the flags |
| PUBREL, SUBSCRIBE, UNSUBSCRIBE | `0010` |

- `FixedHeader::Decode(version, firstByte, remainingLength)` checks the type and the flags against the table, and the Remaining Length against `MaxVariableByteInteger`. A reserved type, or flags that differ from the table, return `protocolError`. A Remaining Length above the maximum returns `outOfRange`.
- `FixedHeader::Encode(writer)` writes the first byte and the Remaining Length. It refuses a type of 0 or above 15, and flags that differ from the table, with `invalidData`. Flags above four bits return `outOfRange`. The same flags that `Decode` reports as `protocolError` in a received packet are reported as `invalidData` here, because the caller built the packet.
- `FixedHeader::GetEncodedSize(remainingLength)` is the size of the fixed header for a given Remaining Length: one byte, then one to four bytes of Remaining Length.

## Packet Structs

Each struct below has a `GetRemainingLength`, an `Encode` and a `Decode`. The signatures are in [Encode, EncodeHead and Decode](#encode-encodehead-and-decode).

**CONNECT, CONNACK and the packets with no body.** These are in `ConnectPacket.h`.

| Struct | Fields | Notes |
|--------|--------|-------|
| `ConnectPacket` | `version`, `cleanSession`, `keepAliveSeconds`, `clientIdentifier`, `will`, `userName`, `password` | `version` is `Version311` for a decoded packet. `will` is `std::optional<Will>`, `userName` is `std::optional<std::string_view>` and `password` is `std::optional<std::span<const uint8>>`. |
| `Will` | `topic`, `message`, `quality`, `retain` | The Will of MQTT 3.1.2.5 to 3.1.2.7. |
| `ConnectAcknowledgePacket` | `sessionPresent`, `code` | `code` is the Connect Return code as a raw byte. |
| `PingRequestPacket`, `PingResponsePacket`, `DisconnectPacket` | None | Each one is the fixed header alone. |

`ConnectPacket` carries its protocol level in its `version` field, so its `GetRemainingLength()`, `Encode(writer)` and `Decode(flags, body)` take no `ProtocolVersion` argument. Its `Decode` always sets `version` to `Version311`.

**PUBLISH and the acknowledgements.** These are in `PublishPacket.h`.

| Struct | Fields | Notes |
|--------|--------|-------|
| `PublishPacket` | `topic`, `payload`, `quality`, `retain`, `duplicate`, `packetIdentifier` | `topic` is a Topic Name. `payload` may be empty. `packetIdentifier` is used only when `quality` is above `AtMostOnce`. A decoded QoS 0 packet has `packetIdentifier` 0. |
| `PublishResponsePacket` | `type`, `packetIdentifier` | One struct for PUBACK, PUBREC, PUBREL and PUBCOMP. `type` says which one it is. |

**SUBSCRIBE and the acknowledgements.** These are in `SubscribePacket.h`.

| Struct | Fields | Notes |
|--------|--------|-------|
| `Subscription` | `filter`, `quality` | One entry of a SUBSCRIBE: a Topic Filter and its Requested QoS. |
| `SubscriptionList` | None; it has `GetCount()`, `begin()` and `end()` | A list to send is a view over the caller's array of `Subscription`. A decoded list is a view over the body. |
| `SubscribePacket` | `packetIdentifier`, `subscriptions` | `subscriptions` is a `SubscriptionList`. |
| `SubscribeAcknowledgePacket` | `packetIdentifier`, `returnCodes` | `returnCodes` is a `std::span<const uint8>`, one byte for each filter. The values are those of `SubscribeReturnCode`: `0x00`, `0x01`, `0x02` and `0x80`. |
| `TopicFilterList` | None; it has `GetCount()`, `begin()` and `end()` | The entries of an UNSUBSCRIBE: a Topic Filter each, with no Requested QoS. |
| `UnsubscribePacket` | `packetIdentifier`, `filters` | `filters` is a `TopicFilterList`. |
| `UnsubscribeAcknowledgePacket` | `packetIdentifier` | Its Remaining Length is always 2. |

A `SubscriptionList` and a `TopicFilterList` iterate as input ranges. Each step yields a `Subscription` or a `std::string_view` by value, so a range-based `for` works for a list to send and for a decoded one. A decoded list has already been checked entry by entry in `Decode`, so iterating it cannot fail.

## Views Into the Caller's Buffer

No packet copies a string or a payload.

- The fields of a packet to encode are views over the caller's data. The data must stay valid until `Encode` returns.
- The fields of a decoded packet are views over the body that `Decode` was given. The `ConnectPacket` strings, the `PublishPacket` topic and payload, the subscription filters and the SUBACK return codes all point into the body. The body must outlive the struct.
- `PacketReceiver` owns the bytes that it reads, so a packet that it hands out is a view into its own buffer. The view is valid until `Release()`.

A decoded packet holds no copy, so it is valid only as long as the bytes under it.

## Encode, EncodeHead and Decode

The three operations share a contract. `Encode` checks the fields first, and then checks the whole packet against the room left in the `Writer`. When either check fails, nothing is written.

| Operation | Signature | Returns |
|-----------|-----------|---------|
| `GetRemainingLength` | `(version)` | `Result<uint32>`: the bytes after the fixed header. Where the packet has fields to check, the checks run here too. |
| `Encode` | `(version, writer)` | `ResultStatus`. `bufferOverflow` when the packet and its header do not fit in the rest of the buffer. |
| `Decode` | `(version, flags, body)` | `Result` of the packet. `flags` is the low nibble of the first byte. The fixed header is read by the caller, or by `PacketReceiver`. |

There are two exceptions. `ConnectPacket` takes no `version` (see [Packet Structs](#packet-structs)). `PublishResponsePacket` is one struct for four packets, so its `Decode` takes the packet type before the flags: `Decode(version, type, flags, body)`. Each header gives the exact signature of every method.

`PublishPacket` has one more operation.

- `EncodeHead(version, writer)` writes the fixed header and the variable header of a PUBLISH, but not the payload. The Remaining Length still counts the payload. The caller then sends `payload.size()` bytes after the head, and the bytes equal what `Encode` gives. A large payload does not have to be copied into the packet buffer.

The rules that a received packet can break are checked in `Decode`, and the same rules are checked in `Encode` for the packet being built. A breach of such a rule is `protocolError` in `Decode`, because the peer broke it, and `invalidData` in `Encode`, because the caller did. A string that is not valid UTF-8 is `invalidData` on both sides.

## Receiving: PacketReceiver

`PacketReceiver<BufferSize>` reads whole packets from a connection, one at a time. It owns a buffer of `BufferSize` bytes, which is a member, so the size is part of the type. A connection owns one receiver. The largest packet that the receiver accepts is `BufferSize` bytes, with its fixed header.

`Receive(connection, version, timeoutMs)` returns `Result<bool>`:

- `true`: a complete packet is held. `GetPacket()` gives it until `Release()`.
- `false`: the packet is not complete yet, or the read timed out with nothing received. The caller loops on its own clock.
- an error: the packet cannot be accepted, or the connection failed. The caller closes the connection and calls `Reset()`.

`Receive` reads from the connection at most once per call. A packet that is already in the buffer comes back without a read. The receiver checks the type and the flags of a packet as soon as its first byte arrives, so a bad packet is refused without waiting for its other bytes.

`GetPacket()` returns a `const Packet&`, which holds the `header` and the `body` as a `std::span<const uint8>`. Call it after `Receive` returned `true`.

`Release()` drops the held packet. The bytes after it move to the front of the buffer. They may be the start of the next packet, which the next `Receive` completes. Release without a held packet does nothing.

`Reset()` drops every buffered byte and any held packet. The caller calls it for a new connection, after the old one is closed.

**The busy rule.** A `Receive` while a packet is held returns `busy`. It reads nothing and changes nothing: the held packet stays valid. The connection is not at fault, so the caller releases the packet and calls `Receive` again. It does not close the connection.

## Errors

The status says what kind of fault the bytes or the call have. The table lists the statuses of this part.

| Status | Meaning | Where it comes from |
|--------|---------|---------------------|
| `invalidData` | Malformed: a body of the wrong layout, a body that ends inside a field, a string that is not valid UTF-8 or has a U+0000, a byte after the last field, or a field the packet does not allow when it is encoded. | `Decode`, `Encode`, `Reader`, `Writer` |
| `protocolError` | A received packet that breaks a MUST rule of the spec: a reserved type, flags that differ from the table, a Packet Identifier of 0, a wildcard or empty Topic Name, QoS 3, a DUP flag at QoS 0, a reserved connect flag. | `Decode`, `FixedHeader::Decode`, `PacketReceiver` |
| `bufferOverflow` | The packet, or the part of it being written, does not fit in the rest of the buffer. Nothing is written. | `Writer`, `Encode`, `EncodeHead` |
| `outOfRange` | A value above its limit: a Variable Byte Integer above 268435455, binary data above 65535 bytes, a Remaining Length above the maximum, a packet larger than the receiver's buffer, or a return code of CONNACK above 5 when it is encoded. | `Writer`, `GetRemainingLength`, `Encode`, `PacketReceiver` |
| `outOfBounds` | A read that runs past the end of the packet. The position does not move. | `Reader` |
| `notSupported` | `Version5`, until MQTT 5.0 is added. A CONNECT whose protocol level is not 4 is `notSupported` in `Decode`, so the broker can answer it with the unacceptable protocol level code. | Every packet method, `ConnectPacket::Decode` |
| `busy` | A `Receive` while a packet is held. | `PacketReceiver` |
| `noConnection` | The connection was closed by the peer. | The connection, through `Receive` |

A received packet with a bad layout is `invalidData`, and one that breaks a rule is `protocolError`. Both are faults of the received bytes. A `notSupported` is not a fault of the bytes: it means the code does not implement the requested version or protocol level yet.

## Topics

`Topic` has three static functions. The two checks are not `constexpr`, and they run at run time. `Matches` is `constexpr`.

- `Topic::IsValidName(name)`: a Topic Name, which a PUBLISH carries. It is one to 65535 bytes of valid UTF-8 with no U+0000, and it has no `+` and no `#` (MQTT 3.1.1 sections 4.7.1 and 4.7.3). An empty name is not valid. The levels may be empty, so `/` and `//` are valid names.
- `Topic::IsValidFilter(filter)`: a Topic Filter, which a SUBSCRIBE or an UNSUBSCRIBE carries. It has the same string rules. `+` must be the whole of its level, and `#` must be the whole of its level and the last one (MQTT 3.1.1 section 4.7.1). So `sport/#` and `+/+` are valid, and `sport#`, `a/#/b` and `#a` are not.
- `Topic::Matches(filter, name)`: true when the Topic Name matches the Topic Filter (MQTT 3.1.1 section 4.7). The inputs must already be valid, and the function does not check them. Matching is done level by level, character for character, with no normalization. `+` matches one level, and `#` matches the rest of the levels and also the parent level itself. A name that starts with `$` is not matched by a filter that starts with `+` or `#` (MQTT 3.1.1 section 4.7.2).

The examples below are the ones of the tests, with the results that the spec gives.

| Filter | Name | Matches |
|--------|------|---------|
| `sport/tennis/player1/#` | `sport/tennis/player1` | yes: `#` includes its parent level |
| `sport/tennis/player1/#` | `sport/tennis/player2` | no |
| `sport/#` | `sport` | yes |
| `sport/#` | `sportx` | no: the levels are compared whole |
| `sport/+` | `sport` | no: `+` needs a level |
| `sport/+` | `sport/` | yes: an empty level is a level |
| `+/+` | `/finance` | yes |
| `+` | `/finance` | no |
| `#` | `$SYS/monitor/Clients` | no: the `$` rule |
| `$SYS/#` | `$SYS/monitor/Clients` | yes |
| `+/monitor/Clients` | `$SYS/monitor/Clients` | no: the `$` rule |
| `sport/tennis/` | `sport/tennis` | no |
| `Accounts` | `ACCOUNTS` | no: the match is case-sensitive |

## Example: Encoding and Decoding a PUBLISH

The example encodes a QoS 1 PUBLISH into a caller's buffer, then reads the bytes back. The fixed header is split by hand, because `Decode` takes the flags and the body.

```cpp
#include <Protocols/Network/Mqtt/Data.h>
#include <Protocols/Network/Mqtt/Packet.h>
#include <Protocols/Network/Mqtt/PublishPacket.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <span>

// Encodes a QoS 1 PUBLISH into buffer, then decodes the bytes back. Returns true when the decoded packet has the topic, the identifier and the payload size that were encoded.
bool EncodeThenDecodePublish(std::span<uint8> buffer) {
	const std::array<uint8, 3> payloadBytes = { 0x68, 0x69, 0x21 };
	Mqtt::PublishPacket publish;
	publish.topic = "sensor/temp";
	publish.payload = payloadBytes;
	publish.quality = Mqtt::QualityOfService::AtLeastOnce;
	publish.packetIdentifier = 7U;

	Mqtt::Writer writer(buffer);
	if (publish.Encode(Mqtt::ProtocolVersion::Version311, writer) != ResultStatus::ok) {
		return false;
	}

	// The first byte, then the Remaining Length, then the body that Decode takes.
	std::span<const uint8> bytes = std::span<const uint8>(buffer).first(writer.GetSize());
	Mqtt::Reader reader(bytes);
	Result<uint8> firstByte = reader.ReadByte();
	if (firstByte.IsErr()) {
		return false;
	}

	Result<uint32> remainingLength = reader.ReadVariableByteInteger();
	if (remainingLength.IsErr()) {
		return false;
	}

	std::span<const uint8> body = bytes.last(reader.GetRemaining());
	uint8 flags = static_cast<uint8>(firstByte.Value() & 0x0FU);
	Result<Mqtt::PublishPacket> decoded = Mqtt::PublishPacket::Decode(Mqtt::ProtocolVersion::Version311, flags, body);
	if (decoded.IsErr()) {
		return false;
	}

	return decoded.Value().topic == publish.topic &&
		decoded.Value().packetIdentifier == publish.packetIdentifier &&
		decoded.Value().payload.size() == payloadBytes.size();
}
```

The first byte that `Encode` writes is `0x32`: type 3, DUP clear, QoS 1, RETAIN clear. The Remaining Length is 18: two bytes of topic length, the 11 bytes of `sensor/temp`, two bytes of Packet Identifier and three bytes of payload. The decoded `topic` and `payload` are views into `buffer`, so `buffer` must stay valid while the decoded packet is used.

## Example: Receiving a Packet

`PacketReceiver` reads from a connection, and the caller uses the packet it holds. The example waits up to 100 ms for a PINGRESP, which is the answer to a PINGREQ. It releases the held packet in every case where one was received, so the next call reads the next packet.

```cpp
#include <Adapter/SocketAdapter.h>
#include <Protocols/Network/Mqtt/PacketReceiver.h>
#include <Protocols/Network/Mqtt/SocketTransport.h>
#include <Utilities/Result/Result.h>

// One receive step: waits up to 100 ms for a packet, and reports whether it was a PINGRESP. A held packet is released before the call returns.
Result<bool> ReceivePingResponse(Mqtt::PacketReceiver<256>& receiver, Mqtt::SocketTransport<SocketAdapter>& transport) {
	Result<bool> received = receiver.Receive(transport, Mqtt::ProtocolVersion::Version311, 100U);
	if (received.IsErr() || !received.Value()) {
		return received;
	}

	bool isPingResponse = receiver.GetPacket().header.type == Mqtt::PacketType::PingResponse;
	receiver.Release();
	return isPingResponse;
}
```

The size of 256 bytes is the largest packet that this receiver takes. A PUBLISH larger than that is refused with `outOfRange`, and the caller closes the connection and calls `Reset()`.

## Version 5.0

The MQTT 5.0 packets are in `Common/Protocols/Network/Mqtt/Version5/`, in namespace `Mqtt::Version5`. They do not change the MQTT 3.1.1 headers, which still refuse `Version5` with `notSupported`. Part 1a of the 5.0 work has the property codec, the reason codes and the connection packets: CONNECT, CONNACK, DISCONNECT and AUTH. Part 1b, which is here too, has PUBLISH, its four acknowledgements, SUBSCRIBE, SUBACK, UNSUBSCRIBE and UNSUBACK. The client and the broker do not use the 5.0 packets yet.

| File | Holds |
|------|-------|
| `ReasonCode.h` | `ReasonCode`, every reason code of section 2.4, and `IsReasonCodeAllowed`, which checks a code against the packets that may carry it |
| `Properties.h` | `PropertyReader`, `PropertyWriter`, `PropertyCursor`, `UserPropertyView` and the property table of section 2.2.2.2 |
| `ConnectPackets.h` | `ConnectPacket`, `WillMessage`, `ConnectAcknowledgePacket`, `DisconnectPacket`, `AuthenticationPacket`, and the 5.0 copies of `PingRequestPacket` and `PingResponsePacket` |
| `PublishPackets.h` | `PublishPacket` with `EncodeHead`, `PublishResponsePacket` for PUBACK, PUBREC, PUBREL and PUBCOMP, and `SubscriptionIdentifierList` |
| `SubscribePackets.h` | `SubscribePacket`, `SubscribeAcknowledgePacket`, `UnsubscribePacket`, `UnsubscribeAcknowledgePacket`, `SubscriptionOptions`, `Subscription`, `SubscriptionList`, `TopicFilterList`, and `ParseSharedSubscriptionFilter` |

**Status of a fault.** A body with the wrong layout, a property the packet does not allow, a value that does not fit its type, or a string that is not valid UTF-8 is a Malformed Packet, which `Decode` returns as `invalidData`. A body that parses but breaks a MUST is a Protocol Error, which `Decode` returns as `protocolError`. A CONNECT whose protocol level is not 5 is `notSupported`, so that the server can answer with code 0x84. `Encode` returns `invalidData` for a field that `Decode` would refuse, and it writes nothing.

**The property codec.** A property block is a Variable Byte Integer Property Length and then the properties. The codec reads and writes each data type of section 1.5: a Byte, a Two Byte Integer, a Four Byte Integer, a Variable Byte Integer, a UTF-8 string, a UTF-8 string pair and binary data. These are the rules that `PropertyReader::Read` checks, with the status of each:

- The Property Length is a minimal Variable Byte Integer (MQTT-1.5.5-1), and it is no longer than the body: `invalidData` otherwise.
- An identifier that is not in the table, or one that the packet does not allow, is `invalidData`.
- A property that repeats, where the table does not allow a repeat, is `protocolError`. A User Property may repeat in every packet, and a Subscription Identifier may repeat only in PUBLISH.
- A Subscription Identifier of 0 is `protocolError` (section 3.3.2.3.8).
- A flag property (Request Problem Information, Retain Available and the like) that is not 0 or 1 is `protocolError`.
- A string with a U+0000 or invalid UTF-8 is `invalidData` (MQTT-1.5.4-1 and -2).

`PropertyReader::Find` and the typed `Find...` functions return the first property with the identifier, or nothing. `GetCursor` walks every property, which is how a repeated User Property is read. `UserPropertyView` holds the User Properties of a packet, and `PropertyWriter` writes each property after checking the room and the value. The writer does not write a property that it would refuse.

**The reason codes.** `ReasonCode` has the 45 codes of section 2.4, with the shared values 0x00 for Success, Normal disconnection and Granted QoS 0. `IsReasonCodeAllowed` checks a code against the packet that carries it, from the Packet column of the table. A code that the packet does not allow is `protocolError` on decode, and `invalidData` when encoded.

**The connection packets.** Each packet has `Encode(Writer&)` and a static `Decode(flags, body)`, as the 3.1.1 packets do. The fields are views into the caller's buffer. The rules that `Decode` checks are the ones of sections 3.1, 3.2, 3.14 and 3.15. Some of them:

- The protocol name is `MQTT`, and the flags of the fixed header are 0 (MQTT-2.1.3-1).
- The reserved connect flag is 0 (MQTT-3.1.2-3). A Will QoS of 3 is a Malformed Packet (MQTT-3.1.2-12). A Will QoS or a Will Retain without a Will Flag is a Protocol Error (MQTT-3.1.2-11, -13).
- A Password may come without a User Name. The MQTT 3.1.1 rule that forbids it (MQTT-3.1.2-22) is gone in 5.0.
- A Receive Maximum or a Maximum Packet Size of 0 is a Protocol Error, in CONNECT and in CONNACK (sections 3.1.2.11.3, 3.1.2.11.4, 3.2.2.3.3 and 3.2.2.3.6).
- CONNACK with Session Present 1 needs the reason code 0x00 (MQTT-3.2.2-6). The reserved acknowledge flags are 0 (MQTT-3.2.2-1).
- A Will Topic with a wildcard is a Protocol Error, because the will is published as a PUBLISH and a Topic Name has no wildcard (MQTT-4.7.0-1).
- DISCONNECT and AUTH have short forms. A DISCONNECT with the Remaining Length of 0 is Normal disconnection with no properties, and one with Remaining Length 1 is the reason code alone. An AUTH with Remaining Length 0 is Success with no properties. An AUTH of one byte is `invalidData`, since section 3.15.2 has no form for it.

**The PUBLISH packet.** `PublishPacket` has the DUP, QoS and RETAIN flags, the topic, the Packet Identifier, and each property of section 3.3.2.3 as a typed field: `payloadFormatIndicator`, `messageExpiryInterval`, `topicAlias`, `responseTopic`, `correlationData`, `subscriptionIdentifiers`, `contentType` and `userProperties`. The payload is a view. The topic may be empty when a Topic Alias is present (section 3.3.2.3.4). `EncodeHead` writes everything but the payload, and its Remaining Length counts the payload, as the 3.1.1 packet does. Each rule has the status that the spec gives:

- A QoS of 3 is a Malformed Packet (MQTT-3.3.1-4), `invalidData`. DUP 1 with QoS 0 is a Protocol Error (MQTT-3.3.1-2), `protocolError`.
- A Topic Name with a wildcard is a Protocol Error (MQTT-3.3.2-2). An empty Topic Name with no Topic Alias is a Protocol Error (section 3.3.2.3.4).
- A Topic Alias of 0 is a Protocol Error (MQTT-3.3.2-8), and so is a Response Topic with a wildcard (MQTT-3.3.2-14). A Packet Identifier of 0 at QoS above 0 is a Protocol Error (MQTT-2.3.1-1).
- The Subscription Identifiers repeat, one for each subscription that matched. Each is 1 to 268,435,455 (section 3.3.2.3.8), and a value of 0 is a Protocol Error. `SubscriptionIdentifierList` iterates them, both for a list to send and for a decoded one.

**The acknowledgements.** `PublishResponsePacket` is one struct for PUBACK, PUBREC, PUBREL and PUBCOMP, and its `type` says which. Each one has the Packet Identifier, a Reason Code, the Reason String and the User Properties. A Reason Code that the packet may not carry is a Protocol Error when decoded (sections 3.4.2.1 to 3.7.2.1), and `Encode` refuses it with `invalidData`. PUBREL has the fixed header flags 0010, and any other flags are a Malformed Packet (MQTT-3.6.1-1).

**The short forms.** Remaining Length 2 is the Packet Identifier with the Reason Code 0x00 and no properties (sections 3.4.2.1 and 3.4.2.2.1, and the same for the others). Remaining Length 3 is the Packet Identifier and a Reason Code with no properties, and `Decode` reads both. `Encode` writes the Remaining Length 2 form whenever the reason is Success and there are no properties. Any other packet is written with its Property Length, even when that length is 0.

**The subscription options and the shared subscriptions.** `SubscriptionOptions` holds the Maximum QoS, No Local, Retain As Published and `RetainHandling`, and `GetByte` and `FromByte` convert them to and from the options byte (section 3.8.3.1). A `Subscription` is a Topic Filter with its options, and `SubscriptionList` iterates the entries of a SUBSCRIBE as views. `SubscribePacket::Decode` refuses the flags other than 0010 and a Packet Identifier of 0 with `invalidData` and `protocolError` (MQTT-3.8.1-1 and MQTT-2.3.1-1). A reserved bit of the options byte is a Malformed Packet (MQTT-3.8.3-5). A Maximum QoS of 3 and a Retain Handling of 3 are Protocol Errors (section 3.8.3.1). So is No Local on a Shared Subscription (MQTT-3.8.3-4), and so is a payload with no entry (MQTT-3.8.3-2). A Topic Filter that is not valid is a Protocol Error, as the `Topic` rules give it.

`ParseSharedSubscriptionFilter` recognises `$share/{ShareName}/{filter}` (section 4.8.2). A filter that does not start with `$share/` is an ordinary filter, and the result holds nothing. For a shared filter the ShareName must be at least one character and must not contain `/`, `+` or `#` (MQTT-4.8.2-1 and MQTT-4.8.2-2), and the inner filter must be a valid Topic Filter. Otherwise the result is `protocolError`. The packets only parse shared subscriptions. Delivery to one subscriber at a time is the broker's part.

**SUBACK, UNSUBSCRIBE and UNSUBACK.** `SubscribeAcknowledgePacket` carries one Reason Code for each Topic Filter, in order, and each code must be one that SUBACK may carry (section 3.9.3, Table 3-8). `UnsubscribePacket` carries the User Properties and at least one filter (MQTT-3.10.3-2), and an UNSUBSCRIBE with no payload is a Protocol Error. `UnsubscribeAcknowledgePacket` carries one Reason Code for each filter, each one that UNSUBACK may carry (section 3.11.3). The codes of the acknowledgements are views over the payload, so a decoded packet points into its buffer.

`PingRequestPacket` and `PingResponsePacket` are copies of the 3.1.1 packets, without the protocol version. MQTT 5.0 does not change them, and the 3.1.1 headers are not changed.

The example encodes a 5.0 CONNECT with a Session Expiry Interval and a Receive Maximum, then decodes a CONNACK that the spec's layout gives.

```cpp
#include <Protocols/Network/Mqtt/Data.h>
#include <Protocols/Network/Mqtt/Version5/ConnectPackets.h>
#include <Protocols/Network/Mqtt/Version5/ReasonCode.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <span>

// Encodes a 5.0 CONNECT into buffer, then decodes a CONNACK of 5.0. Returns true when both succeed and the CONNACK carries a Receive Maximum of 20.
bool EncodeConnectThenDecodeAcknowledge(std::span<uint8> buffer) {
	Mqtt::Version5::ConnectPacket connect;
	connect.clientIdentifier = "sensor-1";
	connect.sessionExpiryInterval = 3600U;
	connect.receiveMaximum = 10U;

	Mqtt::Writer writer(buffer);
	if (connect.Encode(writer) != ResultStatus::ok) {
		return false;
	}

	// CONNACK: the fixed header 0x20 and Remaining Length 6, then Session Present 0, reason 0x00, a Property Length of 3, and Receive Maximum 20.
	static constexpr std::array<uint8, 8> acknowledgeBytes = { 0x20, 0x06, 0x00, 0x00, 0x03, 0x21, 0x00, 0x14 };
	std::span<const uint8> body = std::span<const uint8>(acknowledgeBytes).subspan(2);
	Result<Mqtt::Version5::ConnectAcknowledgePacket> acknowledge = Mqtt::Version5::ConnectAcknowledgePacket::Decode(0U, body);
	if (acknowledge.IsErr()) {
		return false;
	}

	return acknowledge.Value().reasonCode == Mqtt::Version5::ReasonCode::Success &&
		acknowledge.Value().receiveMaximum.value_or(0U) == 20U;
}
```

`Encode` writes the bytes into `buffer`, and the 5.0 CONNECT is one packet with the Property Length before the properties, as section 3.1.2.11 requires. The decoded fields are views into `acknowledgeBytes`, so the bytes must stay valid while the packet is used.

The example encodes a 5.0 PUBLISH with a Topic Alias and a User Property, then decodes a SUBSCRIBE with two entries from the bytes that section 3.8 gives.

```cpp
#include <Protocols/Network/Mqtt/Data.h>
#include <Protocols/Network/Mqtt/Version5/PublishPackets.h>
#include <Protocols/Network/Mqtt/Version5/SubscribePackets.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>

// Encodes a 5.0 PUBLISH into buffer, with the topic "sensor/temp" sent as Topic Alias 3 and one User Property. Then decodes a SUBSCRIBE of two
// entries. Returns true when the PUBLISH encodes, and the SUBSCRIBE decodes with its two entries.
bool PublishWithAliasThenDecodeSubscribe(std::span<uint8> buffer) {
	// The payload and the User Property have static storage, so the views in the packet stay valid while it is encoded.
	static constexpr std::array<uint8, 2> payloadBytes = { 'o', 'k' };
	static constexpr std::array<uint8, 7> userPropertyBytes = { 0x26U, 0x00U, 0x01U, 'k', 0x00U, 0x01U, 'v' };

	Mqtt::Version5::PublishPacket publish;
	publish.topic = "sensor/temp";
	publish.topicAlias = 3U;
	publish.userProperties = Mqtt::Version5::UserPropertyView(std::span<const uint8>(userPropertyBytes));
	publish.payload = payloadBytes;

	Mqtt::Writer writer(buffer);
	if (publish.Encode(writer) != ResultStatus::ok) {
		return false;
	}

	// SUBSCRIBE: the fixed header 0x82 and Remaining Length 15, then the Packet Identifier 1, an empty Property Length, and the two entries
	// "a/b" with QoS 1 and "c/#" with QoS 2. Decode takes the flags and the body, which is the bytes after the fixed header.
	static constexpr std::array<uint8, 17> subscribeBytes = {
		0x82U, 0x0FU, 0x00U, 0x01U, 0x00U,
		0x00U, 0x03U, 'a', '/', 'b', 0x01U,
		0x00U, 0x03U, 'c', '/', '#', 0x02U
	};
	std::span<const uint8> body = std::span<const uint8>(subscribeBytes).subspan(2U);
	Result<Mqtt::Version5::SubscribePacket> subscribe = Mqtt::Version5::SubscribePacket::Decode(0x02U, body);
	if (subscribe.IsErr()) {
		return false;
	}

	std::size_t entries = 0U;
	for (Mqtt::Version5::Subscription subscription : subscribe.Value().subscriptions) {
		static_cast<void>(subscription);
		entries++;
	}

	return entries == 2U;
}
```

The PUBLISH sends the topic with the alias, so the receiver maps alias 3 to "sensor/temp". A later PUBLISH may send an empty topic with the same alias. The Remaining Length of the PUBLISH counts its payload, and `EncodeHead` writes the bytes before the payload, for a payload that is sent in pieces.

## Tests

`./test.cmd Mqtt` runs these tests of the packets and the topic rules:

- `TestData.cpp`: the two-byte and four-byte integers, the Variable Byte Integer at every boundary, `RemainingLengthDecoder` fed one byte at a time, the UTF-8 rules with the edges of each range, the string limit of 65535 bytes, and the `Writer` and `Reader` cut at every length. A refused write or read is checked to write nothing and to move nothing.
- `TestTopic.cpp`: the Topic Name and Topic Filter rules, the length limits, and the matcher with the examples of the spec.
- `TestPacket.cpp`: the first byte of every type with its flags, the Remaining Length at each boundary, the reserved types, the refusal of Version5, and the `Encode` refusals that write nothing.
- `TestConnectPacket.cpp`: the byte-exact encodings of CONNECT and CONNACK, each rule of the connect flags and the payload with its own failing case, a body cut short at every length, a trailing byte, and the empty packets.
- `TestVersion5Properties.cpp`: each property data type written and read byte for byte, the Variable Byte Integer at its boundaries and the forms that are refused, the validation of a block by packet, the repeats, the cursors, the User Property view and the writer's refusals.
- `TestVersion5ConnectPackets.cpp`: the full 5.0 CONNECT, CONNACK, DISCONNECT and AUTH byte for byte and back, the short forms, each value rule with its status, a body cut at every length, the Encode refusals, the reason codes of each packet, and PINGREQ and PINGRESP.
- `TestVersion5PublishPackets.cpp`: the 5.0 PUBLISH with every field byte for byte and back, EncodeHead followed by the payload, the empty topic with a Topic Alias, each PUBLISH rule with its status, a body cut in its variable header, the four acknowledgements in their short and full forms, their reason codes, the PUBREL flags, and the refusals of Encode.
- `TestVersion5SubscribePackets.cpp`: the 5.0 SUBSCRIBE with every field byte for byte and back, each Subscription Option byte, each SUBSCRIBE and UNSUBSCRIBE rule with its status, the shared subscription filter and its share name, the empty payloads, the SUBACK and UNSUBACK reason codes, and a body cut in UNSUBACK.
- `TestPublishPacket.cpp`: the byte-exact encodings at each QoS, `EncodeHead` followed by the payload, the round trips over every combination of QoS, RETAIN and DUP, each rule of PUBLISH, and the four acknowledgements.
- `TestSubscribePacket.cpp`: the examples of SUBSCRIBE, SUBACK, UNSUBSCRIBE and UNSUBACK in both directions, the lists, each rule in `Decode` and `Encode`, and a body cut short at every length.
- `TestPacketReceiver.cpp`: a packet split at every byte, several packets in one chunk, the size limit at the buffer size and one byte over it, the refusal of a bad fixed header, timeouts, a peer close in the middle of a packet, `Reset` after an error, and `Receive` while a packet is held.
