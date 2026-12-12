// The PacketReceiver of MQTT 3.1.1 section 2.2: a packet split at every byte boundary, one byte per chunk, several packets in one chunk
// that are released in turn, a zero-length body, a packet of exactly the buffer size and one byte more, the Remaining Length of five
// bytes, a bad fixed header, timeouts and a peer close in the middle of a packet, Reset after an error, and the usage error of a
// Receive while a packet is held. The packets are encoded with the packet structs, and the expected bodies are the bytes that follow
// the fixed header in the encoding.
#include "FakeTransport.h"
#include <VhalCheck.h>
#include <Protocols/Network/Mqtt/ConnectPacket.h>
#include <Protocols/Network/Mqtt/Packet.h>
#include <Protocols/Network/Mqtt/PacketReceiver.h>
#include <Protocols/Network/Mqtt/PublishPacket.h>
#include <Protocols/Network/Mqtt/Transport.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <cstddef>
#include <span>
#include <string_view>
#include <vector>


using Mqtt::FixedHeader;
using Mqtt::Packet;
using Mqtt::PacketReceiver;
using Mqtt::PacketType;
using Mqtt::PingResponsePacket;
using Mqtt::ProtocolVersion;
using Mqtt::PublishPacket;
using Mqtt::Writer;


static constexpr ProtocolVersion Version311 = ProtocolVersion::Version311;
static constexpr ProtocolVersion Version5 = ProtocolVersion::Version5;
static constexpr uint32 TimeoutMs = 100U;
static constexpr std::string_view Host = "broker";
static constexpr uint16 Port = 1883U;


// A packet as it is encoded, and the size of its fixed header, so the body is the bytes after the header.
struct EncodedPacket {
	std::vector<uint8> bytes;
	std::size_t headerSize = 0U;


	std::span<const uint8> Body() const {
		return std::span<const uint8>(bytes).subspan(headerSize);
	}
};


// A PUBLISH at QoS 0 with a payload of payloadSize bytes, the payload counting up from seed.
static EncodedPacket EncodePublish(std::string_view topic, std::size_t payloadSize, uint8 seed) {
	std::vector<uint8> payload(payloadSize, 0U);
	for (std::size_t index = 0; index < payloadSize; index++) {
		payload[index] = static_cast<uint8>(seed + index);
	}

	PublishPacket packet;
	packet.topic = topic;
	packet.payload = payload;
	Result<uint32> remainingLength = packet.GetRemainingLength(Version311);
	VHAL_CHECK(remainingLength.IsOk());

	EncodedPacket encoded;
	encoded.headerSize = FixedHeader::GetEncodedSize(remainingLength.Value());
	encoded.bytes.assign(encoded.headerSize + remainingLength.Value(), 0U);
	Writer writer{ std::span<uint8>(encoded.bytes) };
	VHAL_CHECK_EQ(packet.Encode(Version311, writer), ResultStatus::ok);
	VHAL_CHECK_EQ(writer.GetSize(), encoded.bytes.size());
	return encoded;
}


// PINGRESP: the fixed header of type 13 with no body (MQTT 3.1.1 section 3.13).
static EncodedPacket EncodePingResponse() {
	EncodedPacket encoded;
	encoded.headerSize = 2U;
	encoded.bytes.assign(2U, 0U);
	Writer writer{ std::span<uint8>(encoded.bytes) };
	PingResponsePacket packet;
	VHAL_CHECK_EQ(packet.Encode(Version311, writer), ResultStatus::ok);
	VHAL_CHECK_EQ(writer.GetSize(), 2U);
	return encoded;
}


// Appends the bytes of one packet to a stream.
static void Append(std::vector<uint8>& stream, const EncodedPacket& packet) {
	stream.insert(stream.end(), packet.bytes.begin(), packet.bytes.end());
}


// Appends the first count bytes of one packet to a stream.
static void AppendPrefix(std::vector<uint8>& stream, const EncodedPacket& packet, std::size_t count) {
	stream.insert(stream.end(), packet.bytes.begin(), packet.bytes.begin() + static_cast<std::ptrdiff_t>(count));
}


static bool SameBytes(std::span<const uint8> actual, std::span<const uint8> expected) {
	return std::equal(actual.begin(), actual.end(), expected.begin(), expected.end());
}


static void OpenTransport(FakeTransport& transport) {
	VHAL_CHECK_EQ(transport.Open(Host.data(), Port), ResultStatus::ok);
}


// A connection that reports one byte more than the free part it was given, which the Connection contract does not allow.
struct OverreadConnection {
	ResultStatus Write(std::span<const uint8>, uint32) {
		return ResultStatus::ok;
	}


	Result<uint32> Read(std::span<uint8> buffer, uint32) {
		return static_cast<uint32>(buffer.size() + 1U);
	}


	ResultStatus Close() {
		return ResultStatus::ok;
	}


	bool IsOpen() const {
		return true;
	}
};


static_assert(Mqtt::Connection<OverreadConnection>, "OverreadConnection must satisfy Mqtt::Connection");


// ---------------------------------------------------------------------------------------------------------------------
// Whole packets

static void ReceivesOnePacketInOneChunk() {
	EncodedPacket publish = EncodePublish("a/b", 2U, 0x10U);
	FakeTransport transport;
	OpenTransport(transport);
	transport.Queue(publish.bytes);
	PacketReceiver<64> receiver;

	Result<bool> received = receiver.Receive(transport, Version311, TimeoutMs);
	VHAL_CHECK(received.IsOk());
	VHAL_CHECK(received.Value());
	VHAL_CHECK_EQ(transport.readCount, 1);
	const Packet& packet = receiver.GetPacket();
	VHAL_CHECK_EQ(packet.header.type, PacketType::Publish);
	VHAL_CHECK_EQ(packet.header.remainingLength, 7U);
	VHAL_CHECK(SameBytes(packet.body, publish.Body()));
	receiver.Release();
}


static void ReceivesEverySplitAcrossTwoChunks() {
	EncodedPacket publish = EncodePublish("a/b", 150U, 0x20U);
	VHAL_CHECK_EQ(publish.bytes.size(), 158U);
	for (std::size_t split = 1; split < publish.bytes.size(); split++) {
		FakeTransport transport;
		OpenTransport(transport);
		transport.Queue(std::span<const uint8>(publish.bytes).first(split));
		transport.Queue(std::span<const uint8>(publish.bytes).subspan(split));
		PacketReceiver<300> receiver;

		Result<bool> first = receiver.Receive(transport, Version311, TimeoutMs);
		VHAL_CHECK(first.IsOk());
		VHAL_CHECK(!first.Value());
		Result<bool> second = receiver.Receive(transport, Version311, TimeoutMs);
		VHAL_CHECK(second.IsOk());
		VHAL_CHECK(second.Value());
		VHAL_CHECK_EQ(transport.readCount, 2);
		VHAL_CHECK(SameBytes(receiver.GetPacket().body, publish.Body()));
		receiver.Release();
	}
}


static void ReceivesEveryPacketFromOneByteChunks() {
	EncodedPacket publish = EncodePublish("a/b", 150U, 0x30U);
	FakeTransport transport;
	OpenTransport(transport);
	for (uint8 byte : publish.bytes) {
		transport.Queue(std::span<const uint8>(&byte, 1U));
	}

	PacketReceiver<300> receiver;
	for (std::size_t index = 0; index + 1U < publish.bytes.size(); index++) {
		Result<bool> received = receiver.Receive(transport, Version311, TimeoutMs);
		VHAL_CHECK(received.IsOk());
		VHAL_CHECK(!received.Value());
	}

	Result<bool> last = receiver.Receive(transport, Version311, TimeoutMs);
	VHAL_CHECK(last.IsOk());
	VHAL_CHECK(last.Value());
	VHAL_CHECK_EQ(transport.readCount, static_cast<int>(publish.bytes.size()));
	VHAL_CHECK(SameBytes(receiver.GetPacket().body, publish.Body()));
	receiver.Release();
}


static void ReceivesTwoPacketsFromOneChunkInTurn() {
	EncodedPacket first = EncodePublish("a/b", 2U, 0x40U);
	EncodedPacket second = EncodePingResponse();
	std::vector<uint8> stream;
	Append(stream, first);
	Append(stream, second);
	FakeTransport transport;
	OpenTransport(transport);
	transport.Queue(stream);
	PacketReceiver<64> receiver;

	Result<bool> gotFirst = receiver.Receive(transport, Version311, TimeoutMs);
	VHAL_CHECK(gotFirst.IsOk());
	VHAL_CHECK(gotFirst.Value());
	VHAL_CHECK(SameBytes(receiver.GetPacket().body, first.Body()));
	receiver.Release();

	Result<bool> gotSecond = receiver.Receive(transport, Version311, TimeoutMs);
	VHAL_CHECK(gotSecond.IsOk());
	VHAL_CHECK(gotSecond.Value());
	VHAL_CHECK_EQ(transport.readCount, 1);
	VHAL_CHECK_EQ(receiver.GetPacket().header.type, PacketType::PingResponse);
	receiver.Release();
}


static void ReceivesThreePacketsFromOneChunkInTurn() {
	EncodedPacket first = EncodePublish("a/b", 2U, 0x50U);
	EncodedPacket second = EncodePingResponse();
	EncodedPacket third = EncodePublish("topic/three", 40U, 0x60U);
	std::vector<uint8> stream;
	Append(stream, first);
	Append(stream, second);
	Append(stream, third);
	FakeTransport transport;
	OpenTransport(transport);
	transport.Queue(stream);
	PacketReceiver<128> receiver;

	Result<bool> gotFirst = receiver.Receive(transport, Version311, TimeoutMs);
	VHAL_CHECK(gotFirst.IsOk());
	VHAL_CHECK(gotFirst.Value());
	VHAL_CHECK(SameBytes(receiver.GetPacket().body, first.Body()));
	receiver.Release();

	Result<bool> gotSecond = receiver.Receive(transport, Version311, TimeoutMs);
	VHAL_CHECK(gotSecond.IsOk());
	VHAL_CHECK(gotSecond.Value());
	VHAL_CHECK_EQ(receiver.GetPacket().header.type, PacketType::PingResponse);
	receiver.Release();

	Result<bool> gotThird = receiver.Receive(transport, Version311, TimeoutMs);
	VHAL_CHECK(gotThird.IsOk());
	VHAL_CHECK(gotThird.Value());
	VHAL_CHECK_EQ(transport.readCount, 1);
	VHAL_CHECK(SameBytes(receiver.GetPacket().body, third.Body()));
	receiver.Release();

	Result<bool> none = receiver.Receive(transport, Version311, TimeoutMs);
	VHAL_CHECK(none.IsOk());
	VHAL_CHECK(!none.Value());
	VHAL_CHECK_EQ(transport.readCount, 2);
}


// The first bytes of the next packet arrive with the current one. Release moves them to the front, and the rest comes with a later read.
static void NextPacketCompletesWithALaterRead() {
	EncodedPacket first = EncodePublish("a/b", 2U, 0x70U);
	EncodedPacket second = EncodePublish("a/b", 9U, 0x80U);
	std::vector<uint8> stream;
	Append(stream, first);
	AppendPrefix(stream, second, 4U);
	FakeTransport transport;
	OpenTransport(transport);
	transport.Queue(stream);
	PacketReceiver<64> receiver;

	Result<bool> gotFirst = receiver.Receive(transport, Version311, TimeoutMs);
	VHAL_CHECK(gotFirst.IsOk());
	VHAL_CHECK(gotFirst.Value());
	receiver.Release();

	Result<bool> partial = receiver.Receive(transport, Version311, TimeoutMs);
	VHAL_CHECK(partial.IsOk());
	VHAL_CHECK(!partial.Value());
	VHAL_CHECK_EQ(transport.readCount, 2);

	transport.Queue(std::span<const uint8>(second.bytes).subspan(4U));
	Result<bool> complete = receiver.Receive(transport, Version311, TimeoutMs);
	VHAL_CHECK(complete.IsOk());
	VHAL_CHECK(complete.Value());
	VHAL_CHECK(SameBytes(receiver.GetPacket().body, second.Body()));
	receiver.Release();
}


static void ReceivesZeroLengthBodyPingResponse() {
	EncodedPacket pingResponse = EncodePingResponse();
	VHAL_CHECK_EQ(pingResponse.bytes.size(), 2U);
	VHAL_CHECK_EQ(pingResponse.bytes[0], 0xD0U);
	VHAL_CHECK_EQ(pingResponse.bytes[1], 0x00U);
	FakeTransport transport;
	OpenTransport(transport);
	transport.Queue(pingResponse.bytes);
	PacketReceiver<2> receiver;

	Result<bool> received = receiver.Receive(transport, Version311, TimeoutMs);
	VHAL_CHECK(received.IsOk());
	VHAL_CHECK(received.Value());
	VHAL_CHECK_EQ(receiver.GetPacket().header.type, PacketType::PingResponse);
	VHAL_CHECK_EQ(receiver.GetPacket().header.remainingLength, 0U);
	VHAL_CHECK_EQ(receiver.GetPacket().body.size(), 0U);
	receiver.Release();
}


// ---------------------------------------------------------------------------------------------------------------------
// The buffer size

// A PUBLISH with a 130-byte payload: the Remaining Length is 135, which takes two bytes, so the packet is 1 + 2 + 135 = 138 bytes.
static void PacketOfExactlyBufferSizeIsReceived() {
	EncodedPacket publish = EncodePublish("a/b", 130U, 0x90U);
	VHAL_CHECK_EQ(publish.bytes.size(), 138U);
	FakeTransport transport;
	OpenTransport(transport);
	transport.Queue(publish.bytes);
	PacketReceiver<138> receiver;

	Result<bool> received = receiver.Receive(transport, Version311, TimeoutMs);
	VHAL_CHECK(received.IsOk());
	VHAL_CHECK(received.Value());
	VHAL_CHECK(SameBytes(receiver.GetPacket().body, publish.Body()));
	receiver.Release();
}


// One byte more than the buffer: refused as soon as the header shows the size, before the body arrives.
static void PacketOneByteLargerThanBufferIsOutOfRange() {
	EncodedPacket publish = EncodePublish("a/b", 130U, 0xA0U);
	VHAL_CHECK_EQ(publish.bytes.size(), 138U);
	FakeTransport transport;
	OpenTransport(transport);
	transport.Queue(std::span<const uint8>(publish.bytes).first(3U));
	PacketReceiver<137> receiver;

	Result<bool> received = receiver.Receive(transport, Version311, TimeoutMs);
	VHAL_CHECK(received.IsErr());
	VHAL_CHECK_EQ(received.Error(), ResultStatus::outOfRange);
	VHAL_CHECK_EQ(transport.readCount, 1);
}


// The complete packet, one byte larger than the buffer, arrives in one chunk: the same refusal.
static void CompletePacketOneByteLargerThanBufferIsOutOfRange() {
	EncodedPacket publish = EncodePublish("a/b", 130U, 0xB0U);
	FakeTransport transport;
	OpenTransport(transport);
	transport.Queue(publish.bytes);
	PacketReceiver<137> receiver;

	Result<bool> received = receiver.Receive(transport, Version311, TimeoutMs);
	VHAL_CHECK(received.IsErr());
	VHAL_CHECK_EQ(received.Error(), ResultStatus::outOfRange);
}


// A Remaining Length of four bytes can be far larger than any buffer: 268435455 is refused as outOfRange.
static void LargestRemainingLengthIsOutOfRangeForASmallBuffer() {
	FakeTransport transport;
	OpenTransport(transport);
	std::vector<uint8> stream = { 0x30U, 0xFFU, 0xFFU, 0xFFU, 0x7FU };
	transport.Queue(stream);
	PacketReceiver<64> receiver;

	Result<bool> received = receiver.Receive(transport, Version311, TimeoutMs);
	VHAL_CHECK(received.IsErr());
	VHAL_CHECK_EQ(received.Error(), ResultStatus::outOfRange);
}


// ---------------------------------------------------------------------------------------------------------------------
// Errors in the bytes

// MQTT 3.1.1 section 2.2.3: a Remaining Length of five bytes is not allowed. The fourth byte still has its top bit set, so the
// refusal comes before the fifth byte is read.
static void RemainingLengthOfFiveBytesIsInvalidData() {
	FakeTransport transport;
	OpenTransport(transport);
	std::vector<uint8> stream = { 0x30U, 0x80U, 0x80U, 0x80U, 0x80U, 0x01U };
	transport.Queue(stream);
	PacketReceiver<64> receiver;

	Result<bool> received = receiver.Receive(transport, Version311, TimeoutMs);
	VHAL_CHECK(received.IsErr());
	VHAL_CHECK_EQ(received.Error(), ResultStatus::invalidData);
}


// The five-byte Remaining Length split over two reads: the first four bytes are not yet an error, and the fifth one is.
static void RemainingLengthOfFiveBytesIsInvalidDataAcrossReads() {
	FakeTransport transport;
	OpenTransport(transport);
	std::vector<uint8> first = { 0x30U, 0x80U, 0x80U, 0x80U };
	std::vector<uint8> second = { 0x80U, 0x01U };
	transport.Queue(first);
	transport.Queue(second);
	PacketReceiver<64> receiver;

	Result<bool> partial = receiver.Receive(transport, Version311, TimeoutMs);
	VHAL_CHECK(partial.IsOk());
	VHAL_CHECK(!partial.Value());

	Result<bool> received = receiver.Receive(transport, Version311, TimeoutMs);
	VHAL_CHECK(received.IsErr());
	VHAL_CHECK_EQ(received.Error(), ResultStatus::invalidData);
}


// The type and flags are checked as soon as the first byte arrives: PINGREQ with flags 0001 is refused on its first byte alone.
// The other refusals are a reserved type 0, the reserved type 15 and a Version5 receiver (FixedHeader::Decode).
static void BadFixedHeaderIsRefused() {
	FakeTransport flagsOnly;
	OpenTransport(flagsOnly);
	std::vector<uint8> pingRequestFlags = { 0xC1U };
	flagsOnly.Queue(pingRequestFlags);
	PacketReceiver<64> receiver;

	Result<bool> badFlags = receiver.Receive(flagsOnly, Version311, TimeoutMs);
	VHAL_CHECK(badFlags.IsErr());
	VHAL_CHECK_EQ(badFlags.Error(), ResultStatus::protocolError);
	VHAL_CHECK_EQ(flagsOnly.readCount, 1);

	FakeTransport reservedType;
	OpenTransport(reservedType);
	std::vector<uint8> typeZero = { 0x00U, 0x00U };
	reservedType.Queue(typeZero);
	PacketReceiver<64> otherReceiver;
	Result<bool> reserved = otherReceiver.Receive(reservedType, Version311, TimeoutMs);
	VHAL_CHECK(reserved.IsErr());
	VHAL_CHECK_EQ(reserved.Error(), ResultStatus::protocolError);

	FakeTransport authType;
	OpenTransport(authType);
	std::vector<uint8> typeFifteen = { 0xF0U, 0x00U };
	authType.Queue(typeFifteen);
	PacketReceiver<64> thirdReceiver;
	Result<bool> auth = thirdReceiver.Receive(authType, Version311, TimeoutMs);
	VHAL_CHECK(auth.IsErr());
	VHAL_CHECK_EQ(auth.Error(), ResultStatus::protocolError);

	FakeTransport version5;
	OpenTransport(version5);
	std::vector<uint8> pingResponseBytes = { 0xD0U, 0x00U };
	version5.Queue(pingResponseBytes);
	PacketReceiver<64> fourthReceiver;
	Result<bool> notSupported = fourthReceiver.Receive(version5, Version5, TimeoutMs);
	VHAL_CHECK(notSupported.IsErr());
	VHAL_CHECK_EQ(notSupported.Error(), ResultStatus::notSupported);
}


// ---------------------------------------------------------------------------------------------------------------------
// Timeouts, a peer close, and the connection's errors

static void TimeoutWithNothingReturnsFalse() {
	FakeTransport transport;
	OpenTransport(transport);
	PacketReceiver<64> receiver;

	Result<bool> received = receiver.Receive(transport, Version311, TimeoutMs);
	VHAL_CHECK(received.IsOk());
	VHAL_CHECK(!received.Value());
	VHAL_CHECK_EQ(transport.readCount, 1);
	VHAL_CHECK_EQ(transport.readTimeouts.size(), 1U);
	VHAL_CHECK_EQ(transport.readTimeouts[0], TimeoutMs);
}


// Three bytes arrive, then the read times out, then the rest arrives. The timeout keeps the three bytes.
static void TimeoutInTheMiddleOfAPacketThenTheRestCompletesIt() {
	EncodedPacket publish = EncodePublish("a/b", 130U, 0xC0U);
	FakeTransport transport;
	OpenTransport(transport);
	transport.Queue(std::span<const uint8>(publish.bytes).first(3U));
	PacketReceiver<300> receiver;

	Result<bool> partial = receiver.Receive(transport, Version311, TimeoutMs);
	VHAL_CHECK(partial.IsOk());
	VHAL_CHECK(!partial.Value());

	Result<bool> timedOut = receiver.Receive(transport, Version311, TimeoutMs);
	VHAL_CHECK(timedOut.IsOk());
	VHAL_CHECK(!timedOut.Value());
	VHAL_CHECK_EQ(transport.readCount, 2);

	transport.Queue(std::span<const uint8>(publish.bytes).subspan(3U));
	Result<bool> complete = receiver.Receive(transport, Version311, TimeoutMs);
	VHAL_CHECK(complete.IsOk());
	VHAL_CHECK(complete.Value());
	VHAL_CHECK(SameBytes(receiver.GetPacket().body, publish.Body()));
	receiver.Release();
}


// The peer closes after the first bytes of a packet: the next read is noConnection, which the caller passes to its close.
static void PeerCloseInTheMiddleOfAPacketIsNoConnection() {
	EncodedPacket publish = EncodePublish("a/b", 130U, 0xD0U);
	FakeTransport transport;
	OpenTransport(transport);
	transport.Queue(std::span<const uint8>(publish.bytes).first(10U));
	transport.CloseFromPeer();
	PacketReceiver<300> receiver;

	Result<bool> partial = receiver.Receive(transport, Version311, TimeoutMs);
	VHAL_CHECK(partial.IsOk());
	VHAL_CHECK(!partial.Value());

	Result<bool> closed = receiver.Receive(transport, Version311, TimeoutMs);
	VHAL_CHECK(closed.IsErr());
	VHAL_CHECK_EQ(closed.Error(), ResultStatus::noConnection);
}


// A read error of the connection is passed on as it is.
static void ConnectionErrorIsPassedOn() {
	FakeTransport transport;
	OpenTransport(transport);
	transport.FailRead(ResultStatus::readError);
	PacketReceiver<64> receiver;

	Result<bool> failed = receiver.Receive(transport, Version311, TimeoutMs);
	VHAL_CHECK(failed.IsErr());
	VHAL_CHECK_EQ(failed.Error(), ResultStatus::readError);
}


// A connection that reports more bytes than the free part holds breaks the Connection contract. The receiver refuses it as outOfRange,
// and the buffer is not touched.
static void ReadReportingMoreThanTheFreePartIsOutOfRange() {
	OverreadConnection connection;
	PacketReceiver<8> receiver;

	Result<bool> received = receiver.Receive(connection, Version311, TimeoutMs);
	VHAL_CHECK(received.IsErr());
	VHAL_CHECK_EQ(received.Error(), ResultStatus::outOfRange);
}


// ---------------------------------------------------------------------------------------------------------------------
// Reset and the usage error

// After a refusal the caller closes the connection and calls Reset. The buffered bytes of the old connection are dropped, and a new
// packet on the new connection comes through.
static void ResetAfterErrorLetsANewPacketThrough() {
	FakeTransport transport;
	OpenTransport(transport);
	std::vector<uint8> badLength = { 0x30U, 0x80U, 0x80U, 0x80U, 0x80U, 0x01U };
	transport.Queue(badLength);
	PacketReceiver<64> receiver;

	Result<bool> refused = receiver.Receive(transport, Version311, TimeoutMs);
	VHAL_CHECK(refused.IsErr());
	VHAL_CHECK_EQ(refused.Error(), ResultStatus::invalidData);
	transport.Close();

	receiver.Reset();
	OpenTransport(transport);
	EncodedPacket pingResponse = EncodePingResponse();
	transport.Queue(pingResponse.bytes);

	Result<bool> received = receiver.Receive(transport, Version311, TimeoutMs);
	VHAL_CHECK(received.IsOk());
	VHAL_CHECK(received.Value());
	VHAL_CHECK_EQ(receiver.GetPacket().header.type, PacketType::PingResponse);
	receiver.Release();
}


// A refusal that leaves a partial packet in the buffer: Reset drops it, so the new connection starts at its own first byte.
static void ResetDropsPartialPacketAfterOutOfRange() {
	EncodedPacket publish = EncodePublish("a/b", 130U, 0xE0U);
	FakeTransport transport;
	OpenTransport(transport);
	transport.Queue(std::span<const uint8>(publish.bytes).first(20U));
	PacketReceiver<16> receiver;

	Result<bool> refused = receiver.Receive(transport, Version311, TimeoutMs);
	VHAL_CHECK(refused.IsErr());
	VHAL_CHECK_EQ(refused.Error(), ResultStatus::outOfRange);

	receiver.Reset();
	FakeTransport fresh;
	OpenTransport(fresh);
	EncodedPacket pingResponse = EncodePingResponse();
	fresh.Queue(pingResponse.bytes);

	Result<bool> received = receiver.Receive(fresh, Version311, TimeoutMs);
	VHAL_CHECK(received.IsOk());
	VHAL_CHECK(received.Value());
	VHAL_CHECK_EQ(receiver.GetPacket().header.type, PacketType::PingResponse);
	receiver.Release();
}


// Receive while a packet is held is a usage error: it returns busy, reads nothing, and the held packet stays valid. After Release the
// next packet comes from the buffer with no read.
static void ReceiveWhileHeldIsBusyAndChangesNothing() {
	EncodedPacket first = EncodePublish("a/b", 2U, 0xF0U);
	EncodedPacket second = EncodePingResponse();
	std::vector<uint8> stream;
	Append(stream, first);
	Append(stream, second);
	FakeTransport transport;
	OpenTransport(transport);
	transport.Queue(stream);
	PacketReceiver<64> receiver;

	Result<bool> held = receiver.Receive(transport, Version311, TimeoutMs);
	VHAL_CHECK(held.IsOk());
	VHAL_CHECK(held.Value());
	VHAL_CHECK_EQ(transport.readCount, 1);

	Result<bool> again = receiver.Receive(transport, Version311, TimeoutMs);
	VHAL_CHECK(again.IsErr());
	VHAL_CHECK_EQ(again.Error(), ResultStatus::busy);
	VHAL_CHECK_EQ(transport.readCount, 1);
	VHAL_CHECK(SameBytes(receiver.GetPacket().body, first.Body()));

	receiver.Release();
	Result<bool> next = receiver.Receive(transport, Version311, TimeoutMs);
	VHAL_CHECK(next.IsOk());
	VHAL_CHECK(next.Value());
	VHAL_CHECK_EQ(transport.readCount, 1);
	VHAL_CHECK_EQ(receiver.GetPacket().header.type, PacketType::PingResponse);
	receiver.Release();
}


// Release without a held packet does nothing.
static void ReleaseWithoutAHeldPacketDoesNothing() {
	EncodedPacket publish = EncodePublish("a/b", 2U, 0x01U);
	FakeTransport transport;
	OpenTransport(transport);
	transport.Queue(publish.bytes);
	PacketReceiver<64> receiver;

	receiver.Release();
	Result<bool> received = receiver.Receive(transport, Version311, TimeoutMs);
	VHAL_CHECK(received.IsOk());
	VHAL_CHECK(received.Value());
	VHAL_CHECK(SameBytes(receiver.GetPacket().body, publish.Body()));
	receiver.Release();
}


// After Release, GetPacket gives the empty value, not a view of bytes that the next packet may overwrite.
static void GetPacketIsEmptyAfterRelease() {
	EncodedPacket publish = EncodePublish("a/b", 2U, 0x10U);
	FakeTransport transport;
	OpenTransport(transport);
	transport.Queue(publish.bytes);
	PacketReceiver<64> receiver;

	Result<bool> received = receiver.Receive(transport, Version311, TimeoutMs);
	VHAL_CHECK(received.IsOk());
	VHAL_CHECK(received.Value());
	VHAL_CHECK_EQ(receiver.GetPacket().body.size(), 7U);
	receiver.Release();
	VHAL_CHECK_EQ(receiver.GetPacket().body.size(), 0U);
	VHAL_CHECK_EQ(receiver.GetPacket().header.remainingLength, 0U);
}


int main() {
	ReceivesOnePacketInOneChunk();
	ReceivesEverySplitAcrossTwoChunks();
	ReceivesEveryPacketFromOneByteChunks();
	ReceivesTwoPacketsFromOneChunkInTurn();
	ReceivesThreePacketsFromOneChunkInTurn();
	NextPacketCompletesWithALaterRead();
	ReceivesZeroLengthBodyPingResponse();
	PacketOfExactlyBufferSizeIsReceived();
	PacketOneByteLargerThanBufferIsOutOfRange();
	CompletePacketOneByteLargerThanBufferIsOutOfRange();
	LargestRemainingLengthIsOutOfRangeForASmallBuffer();
	RemainingLengthOfFiveBytesIsInvalidData();
	RemainingLengthOfFiveBytesIsInvalidDataAcrossReads();
	BadFixedHeaderIsRefused();
	TimeoutWithNothingReturnsFalse();
	TimeoutInTheMiddleOfAPacketThenTheRestCompletesIt();
	PeerCloseInTheMiddleOfAPacketIsNoConnection();
	ConnectionErrorIsPassedOn();
	ReadReportingMoreThanTheFreePartIsOutOfRange();
	ResetAfterErrorLetsANewPacketThrough();
	ResetDropsPartialPacketAfterOutOfRange();
	ReceiveWhileHeldIsBusyAndChangesNothing();
	ReleaseWithoutAHeldPacketDoesNothing();
	GetPacketIsEmptyAfterRelease();
	return VhalCheck::Finish("TestPacketReceiver");
}
