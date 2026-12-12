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

## Tests

`./test.cmd Mqtt` runs these tests of the packets and the topic rules:

- `TestData.cpp`: the two-byte and four-byte integers, the Variable Byte Integer at every boundary, `RemainingLengthDecoder` fed one byte at a time, the UTF-8 rules with the edges of each range, the string limit of 65535 bytes, and the `Writer` and `Reader` cut at every length. A refused write or read is checked to write nothing and to move nothing.
- `TestTopic.cpp`: the Topic Name and Topic Filter rules, the length limits, and the matcher with the examples of the spec.
- `TestPacket.cpp`: the first byte of every type with its flags, the Remaining Length at each boundary, the reserved types, the refusal of Version5, and the `Encode` refusals that write nothing.
- `TestConnectPacket.cpp`: the byte-exact encodings of CONNECT and CONNACK, each rule of the connect flags and the payload with its own failing case, a body cut short at every length, a trailing byte, and the empty packets.
- `TestPublishPacket.cpp`: the byte-exact encodings at each QoS, `EncodeHead` followed by the payload, the round trips over every combination of QoS, RETAIN and DUP, each rule of PUBLISH, and the four acknowledgements.
- `TestSubscribePacket.cpp`: the examples of SUBSCRIBE, SUBACK, UNSUBSCRIBE and UNSUBACK in both directions, the lists, each rule in `Decode` and `Encode`, and a body cut short at every length.
- `TestPacketReceiver.cpp`: a packet split at every byte, several packets in one chunk, the size limit at the buffer size and one byte over it, the refusal of a bad fixed header, timeouts, a peer close in the middle of a packet, `Reset` after an error, and `Receive` while a packet is held.
