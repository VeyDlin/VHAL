#include "Vectors.h"
#include <VhalCheck.h>
#include <Protocols/Network/TcpIp/IcmpPacket.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>


// The ICMP message of RFC 792. The messages are the ones written by hand in Vectors.h, with their checksums computed by hand there.
using TcpIp::IcmpPacket;


// The status of a Result: ok, or the error it holds.
template<typename T>
static ResultStatus StatusOf(const Result<T>& result) {
	if (result.IsOk()) {
		return ResultStatus::ok;
	}

	return result.Error();
}


// The echo request decodes to its identifier, its sequence number and the eight data bytes, which are a view into the message.
static void DecodesAnEchoRequest() {
	std::span<const uint8> message(TcpIpVectors::ipv4EchoDatagram.data() + 20, 16);
	Result<IcmpPacket> decoded = IcmpPacket::Decode(message);
	VHAL_CHECK_EQ(StatusOf(decoded), ResultStatus::ok);
	if (decoded.IsOk()) {
		const IcmpPacket& value = decoded.Value();
		VHAL_CHECK_EQ(value.type, IcmpPacket::typeEchoRequest);
		VHAL_CHECK_EQ(value.code, 0);
		VHAL_CHECK_EQ(value.identifier, 0x1234);
		VHAL_CHECK_EQ(value.sequenceNumber, 1);
		VHAL_CHECK_EQ(value.data.size(), 8);
		VHAL_CHECK(value.data[0] == 0x61 && value.data[7] == 0x68);
		VHAL_CHECK(value.data.data() == message.data() + 8);
	}
}


// The echo reply, with the same identifier and data, decodes to type 0.
static void DecodesAnEchoReply() {
	Result<IcmpPacket> decoded = IcmpPacket::Decode(std::span<const uint8>(TcpIpVectors::icmpEchoReply.data(), 16));
	VHAL_CHECK_EQ(StatusOf(decoded), ResultStatus::ok);
	if (decoded.IsOk()) {
		VHAL_CHECK_EQ(decoded.Value().type, IcmpPacket::typeEchoReply);
		VHAL_CHECK_EQ(decoded.Value().identifier, 0x1234);
		VHAL_CHECK_EQ(decoded.Value().data.size(), 8);
	}
}


// The Destination Unreachable decodes to type 3 and code 3, and its data is the 20-byte original header and the eight bytes after it.
// The four unused bytes are not data.
static void DecodesDestinationUnreachable() {
	std::span<const uint8> message(TcpIpVectors::icmpDestinationUnreachable.data(), TcpIpVectors::icmpDestinationUnreachable.size());
	Result<IcmpPacket> decoded = IcmpPacket::Decode(message);
	VHAL_CHECK_EQ(StatusOf(decoded), ResultStatus::ok);
	if (decoded.IsOk()) {
		const IcmpPacket& value = decoded.Value();
		VHAL_CHECK_EQ(value.type, IcmpPacket::typeDestinationUnreachable);
		VHAL_CHECK_EQ(value.code, IcmpPacket::codePortUnreachable);
		VHAL_CHECK_EQ(value.identifier, 0);
		VHAL_CHECK_EQ(value.sequenceNumber, 0);
		VHAL_CHECK_EQ(value.data.size(), 28);
		VHAL_CHECK(value.data[0] == 0x45);
		VHAL_CHECK(value.data[19] == 0x01);
		VHAL_CHECK(value.data[27] == 0x68);
	}
}


// The codes of RFC 792 and RFC 1122 section 3.2.2.1 have the values the RFCs give: 0 to 5, then 6 to 12.
static void DestinationUnreachableCodesHaveTheRfcValues() {
	VHAL_CHECK_EQ(IcmpPacket::codeNetworkUnreachable, 0);
	VHAL_CHECK_EQ(IcmpPacket::codeHostUnreachable, 1);
	VHAL_CHECK_EQ(IcmpPacket::codeProtocolUnreachable, 2);
	VHAL_CHECK_EQ(IcmpPacket::codePortUnreachable, 3);
	VHAL_CHECK_EQ(IcmpPacket::codeFragmentationNeeded, 4);
	VHAL_CHECK_EQ(IcmpPacket::codeSourceRouteFailed, 5);
	VHAL_CHECK_EQ(IcmpPacket::codeDestinationNetworkUnknown, 6);
	VHAL_CHECK_EQ(IcmpPacket::codeHostUnreachableForTypeOfService, 12);
}


// A type that the codecs do not interpret, here 5, decodes to its type and code, and the bytes after the first four are the data. It is
// not refused.
static void DecodesAnUnknownTypeAsPassThrough() {
	std::span<const uint8> message(TcpIpVectors::icmpUnknownType.data(), TcpIpVectors::icmpUnknownType.size());
	Result<IcmpPacket> decoded = IcmpPacket::Decode(message);
	VHAL_CHECK_EQ(StatusOf(decoded), ResultStatus::ok);
	if (decoded.IsOk()) {
		VHAL_CHECK_EQ(decoded.Value().type, 5);
		VHAL_CHECK_EQ(decoded.Value().code, 1);
		VHAL_CHECK_EQ(decoded.Value().identifier, 0);
		VHAL_CHECK_EQ(decoded.Value().data.size(), 8);
		VHAL_CHECK(decoded.Value().data[4] == 0x77);
	}
}


// The echo request encodes byte-exact against its vector: the checksum 5435 is the encoder's, and it is the one computed by hand.
static void EncodesTheEchoRequestByteExact() {
	std::span<const uint8> data(TcpIpVectors::ipv4EchoDatagram.data() + 28, 8);
	IcmpPacket packet;
	packet.type = IcmpPacket::typeEchoRequest;
	packet.identifier = 0x1234;
	packet.sequenceNumber = 1;
	packet.data = data;

	std::array<uint8, 16> buffer{};
	Result<std::size_t> written = packet.Encode(buffer);
	VHAL_CHECK_EQ(StatusOf(written), ResultStatus::ok);
	VHAL_CHECK_EQ(written.Value(), 16);
	VHAL_CHECK(buffer == TcpIpVectors::icmpEchoRequest);
}


// The echo reply encodes byte-exact, with checksum 5C35.
static void EncodesTheEchoReplyByteExact() {
	std::span<const uint8> data(TcpIpVectors::ipv4EchoDatagram.data() + 28, 8);
	IcmpPacket packet;
	packet.type = IcmpPacket::typeEchoReply;
	packet.identifier = 0x1234;
	packet.sequenceNumber = 1;
	packet.data = data;

	std::array<uint8, 16> buffer{};
	VHAL_CHECK_EQ(StatusOf(packet.Encode(buffer)), ResultStatus::ok);
	VHAL_CHECK(buffer == TcpIpVectors::icmpEchoReply);
}


// The Destination Unreachable encodes byte-exact. The identifier and sequence fields hold values here, and the encoder writes zeros in
// the four unused bytes, as the vector has them.
static void EncodesDestinationUnreachableByteExact() {
	std::span<const uint8> data(TcpIpVectors::icmpDestinationUnreachable.data() + 8, 28);
	IcmpPacket packet;
	packet.type = IcmpPacket::typeDestinationUnreachable;
	packet.code = IcmpPacket::codePortUnreachable;
	packet.identifier = 0xFFFF;
	packet.sequenceNumber = 0xFFFF;
	packet.data = data;

	std::array<uint8, 36> buffer{};
	Result<std::size_t> written = packet.Encode(buffer);
	VHAL_CHECK_EQ(StatusOf(written), ResultStatus::ok);
	VHAL_CHECK_EQ(written.Value(), 36);
	VHAL_CHECK(buffer == TcpIpVectors::icmpDestinationUnreachable);
}


// An unknown type encodes its data from byte 4, so it round-trips to the same bytes as the vector.
static void EncodesAnUnknownTypeByteExact() {
	std::span<const uint8> data(TcpIpVectors::icmpUnknownType.data() + 4, 8);
	IcmpPacket packet;
	packet.type = 5;
	packet.code = 1;
	packet.data = data;

	std::array<uint8, 12> buffer{};
	Result<std::size_t> written = packet.Encode(buffer);
	VHAL_CHECK_EQ(StatusOf(written), ResultStatus::ok);
	VHAL_CHECK_EQ(written.Value(), 12);
	VHAL_CHECK(buffer == TcpIpVectors::icmpUnknownType);
}


// A message with a bad checksum is refused with checksumMismatch, for an echo and for an unknown type.
static void RefusesABadChecksum() {
	std::array<uint8, 16> echo{};
	for (std::size_t index = 0; index < echo.size(); index++) {
		echo[index] = TcpIpVectors::ipv4EchoDatagram[20 + index];
	}

	echo[9] = 0x63;
	VHAL_CHECK_EQ(StatusOf(IcmpPacket::Decode(echo)), ResultStatus::checksumMismatch);

	std::array<uint8, 12> unknown = TcpIpVectors::icmpUnknownType;
	unknown[11] = 0x7B;
	VHAL_CHECK_EQ(StatusOf(IcmpPacket::Decode(unknown)), ResultStatus::checksumMismatch);
}


// A message shorter than its header is refused with invalidData: under 4 bytes for any type, and under 8 for an echo or a Destination
// Unreachable.
static void RefusesAShortMessage() {
	std::array<uint8, 3> tiny = { 0x08, 0x00, 0x00 };
	VHAL_CHECK_EQ(StatusOf(IcmpPacket::Decode(tiny)), ResultStatus::invalidData);

	std::array<uint8, 7> shortEcho = { 0x08, 0x00, 0x00, 0x00, 0x12, 0x34, 0x00 };
	VHAL_CHECK_EQ(StatusOf(IcmpPacket::Decode(shortEcho)), ResultStatus::invalidData);

	std::array<uint8, 7> shortUnreachable = { 0x03, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00 };
	VHAL_CHECK_EQ(StatusOf(IcmpPacket::Decode(shortUnreachable)), ResultStatus::invalidData);
}


// A buffer shorter than the message returns bufferOverflow and is not written.
static void EncodeRefusesAShortBufferAndWritesNothing() {
	std::span<const uint8> data(TcpIpVectors::ipv4EchoDatagram.data() + 28, 8);
	IcmpPacket packet;
	packet.type = IcmpPacket::typeEchoRequest;
	packet.data = data;

	std::array<uint8, 15> buffer{};
	for (uint8& byte : buffer) {
		byte = 0xEE;
	}

	VHAL_CHECK_EQ(StatusOf(packet.Encode(buffer)), ResultStatus::bufferOverflow);
	VHAL_CHECK(buffer[0] == 0xEE && buffer[14] == 0xEE);
}


int main() {
	DecodesAnEchoRequest();
	DecodesAnEchoReply();
	DecodesDestinationUnreachable();
	DestinationUnreachableCodesHaveTheRfcValues();
	DecodesAnUnknownTypeAsPassThrough();
	EncodesTheEchoRequestByteExact();
	EncodesTheEchoReplyByteExact();
	EncodesDestinationUnreachableByteExact();
	EncodesAnUnknownTypeByteExact();
	RefusesABadChecksum();
	RefusesAShortMessage();
	EncodeRefusesAShortBufferAndWritesNothing();
	return VhalCheck::Finish("TestIcmpPacket");
}
