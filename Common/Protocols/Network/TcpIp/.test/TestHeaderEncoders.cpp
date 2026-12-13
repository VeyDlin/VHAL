#include "Vectors.h"
#include <VhalCheck.h>
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/TcpIp/EthernetFrame.h>
#include <Protocols/Network/TcpIp/IcmpPacket.h>
#include <Protocols/Network/TcpIp/Ipv4Packet.h>
#include <Protocols/Network/TcpIp/UdpPacket.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <span>


// The header-only encoders, which write a header in front of a payload that is already in the buffer. Each one is run on the bytes of a
// hand-written vector: the payload is copied into the place it has in the frame, the header is written around it, and the result must equal
// the vector byte for byte. A refused call must write nothing.


using namespace TcpIpVectors;

template <std::size_t size>
static bool SameBytes(std::span<const uint8> actual, const std::array<uint8, size>& expected) {
	if (actual.size() != size) {
		return false;
	}

	for (std::size_t index = 0; index < size; index++) {
		if (actual[index] != expected[index]) {
			return false;
		}
	}

	return true;
}


// The Ethernet header of the captured echo frame, 60 bytes with 10 bytes of zero padding. The payload is the 36-byte datagram without its
// padding, so the encoder must write the padding itself.
static void EthernetHeaderWritesThePadding() {
	std::array<uint8, 60> buffer{};
	std::fill(buffer.begin(), buffer.end(), 0xAAU);
	std::copy(ipv4EchoDatagram.begin(), ipv4EchoDatagram.end(), buffer.begin() + TcpIp::EthernetFrame::headerSize);

	TcpIp::EthernetFrame frame;
	frame.destination = MacAddress{ { 0x02, 0x00, 0x00, 0x00, 0x00, 0x02 } };
	frame.source = MacAddress{ { 0x02, 0x00, 0x00, 0x00, 0x00, 0x01 } };
	frame.etherType = TcpIp::EthernetFrame::etherTypeIpv4;

	Result<std::size_t> framed = frame.EncodeHeader(buffer, ipv4EchoDatagram.size());
	VHAL_CHECK(framed.IsOk());
	VHAL_CHECK_EQ(framed.Value(), 60U);
	VHAL_CHECK(SameBytes(std::span<const uint8>(buffer), ethernetEchoFrame));
}


// A buffer one byte short of the padded frame is refused with bufferOverflow, and it is left as it was.
static void EthernetHeaderRefusesAShortBufferAndWritesNothing() {
	std::array<uint8, 59> buffer{};
	std::fill(buffer.begin(), buffer.end(), 0xAAU);

	TcpIp::EthernetFrame frame;
	frame.etherType = TcpIp::EthernetFrame::etherTypeIpv4;

	VHAL_CHECK(frame.EncodeHeader(buffer, ipv4EchoDatagram.size()).IsErr());
	VHAL_CHECK_EQ(buffer[0], 0xAAU);
	VHAL_CHECK_EQ(buffer[58], 0xAAU);
}


// The IPv4 header of the captured echo datagram: the fields are decoded from the vector, the echo is placed after the header, and the header
// is written in front of it. The 20 header bytes must equal the vector's, and the checksum with them.
static void Ipv4HeaderMatchesTheCapturedDatagram() {
	Result<TcpIp::Ipv4Packet> decoded = TcpIp::Ipv4Packet::Decode(ipv4EchoDatagram);
	VHAL_CHECK(decoded.IsOk());

	const TcpIp::Ipv4Packet& original = decoded.Value();
	TcpIp::Ipv4Packet datagram;
	datagram.identification = original.identification;
	datagram.dontFragment = original.dontFragment;
	datagram.moreFragments = original.moreFragments;
	datagram.fragmentOffset = original.fragmentOffset;
	datagram.timeToLive = original.timeToLive;
	datagram.protocol = original.protocol;
	datagram.source = original.source;
	datagram.destination = original.destination;

	std::array<uint8, 36> buffer{};
	std::copy(icmpEchoRequest.begin(), icmpEchoRequest.end(), buffer.begin() + TcpIp::Ipv4Packet::minimumHeaderSize);

	Result<std::size_t> header = datagram.EncodeHeader(buffer, icmpEchoRequest.size());
	VHAL_CHECK(header.IsOk());
	VHAL_CHECK_EQ(header.Value(), 20U);
	VHAL_CHECK(SameBytes(std::span<const uint8>(buffer), ipv4EchoDatagram));
}


// The header of a first fragment: the MF flag and the zero offset come from the decoded fields, and the four payload bytes stay as they were.
static void Ipv4HeaderOfAFirstFragmentMatchesTheVector() {
	Result<TcpIp::Ipv4Packet> decoded = TcpIp::Ipv4Packet::Decode(ipv4FirstFragment);
	VHAL_CHECK(decoded.IsOk());

	const TcpIp::Ipv4Packet& original = decoded.Value();
	TcpIp::Ipv4Packet datagram;
	datagram.identification = original.identification;
	datagram.dontFragment = original.dontFragment;
	datagram.moreFragments = original.moreFragments;
	datagram.fragmentOffset = original.fragmentOffset;
	datagram.timeToLive = original.timeToLive;
	datagram.protocol = original.protocol;
	datagram.source = original.source;
	datagram.destination = original.destination;

	std::array<uint8, 24> buffer{};
	std::copy(original.payload.begin(), original.payload.end(), buffer.begin() + TcpIp::Ipv4Packet::minimumHeaderSize);

	Result<std::size_t> header = datagram.EncodeHeader(buffer, original.payload.size());
	VHAL_CHECK(header.IsOk());
	VHAL_CHECK(SameBytes(std::span<const uint8>(buffer).first(20), std::array<uint8, 20>{
		ipv4FirstFragment[0], ipv4FirstFragment[1], ipv4FirstFragment[2], ipv4FirstFragment[3], ipv4FirstFragment[4],
		ipv4FirstFragment[5], ipv4FirstFragment[6], ipv4FirstFragment[7], ipv4FirstFragment[8], ipv4FirstFragment[9],
		ipv4FirstFragment[10], ipv4FirstFragment[11], ipv4FirstFragment[12], ipv4FirstFragment[13], ipv4FirstFragment[14],
		ipv4FirstFragment[15], ipv4FirstFragment[16], ipv4FirstFragment[17], ipv4FirstFragment[18], ipv4FirstFragment[19] }));
}


// A payload that makes the datagram longer than 65535 bytes is refused with outOfRange, and a buffer shorter than the header with bufferOverflow.
static void Ipv4HeaderRefusesWhatItCannotWrite() {
	TcpIp::Ipv4Packet datagram;
	std::array<uint8, 20> buffer{};
	std::fill(buffer.begin(), buffer.end(), 0xAAU);

	VHAL_CHECK_EQ(datagram.EncodeHeader(buffer, 65516U).Error(), ResultStatus::outOfRange);
	VHAL_CHECK_EQ(buffer[0], 0xAAU);

	datagram.fragmentOffset = 0x2000;
	VHAL_CHECK_EQ(datagram.EncodeHeader(buffer, 4U).Error(), ResultStatus::outOfRange);
	VHAL_CHECK_EQ(buffer[0], 0xAAU);

	datagram.fragmentOffset = 0U;
	std::array<uint8, 19> shortBuffer{};
	VHAL_CHECK_EQ(datagram.EncodeHeader(shortBuffer, 4U).Error(), ResultStatus::bufferOverflow);
}


// The ICMP echo request: the data is placed at the echo header's offset, and the header and the checksum are written around it.
static void IcmpEchoHeaderMatchesTheVector() {
	Result<TcpIp::IcmpPacket> decoded = TcpIp::IcmpPacket::Decode(icmpEchoRequest);
	VHAL_CHECK(decoded.IsOk());

	std::array<uint8, 16> buffer{};
	std::copy(decoded.Value().data.begin(), decoded.Value().data.end(), buffer.begin() + TcpIp::IcmpPacket::echoHeaderSize);

	Result<std::size_t> message = decoded.Value().EncodeHeader(buffer, decoded.Value().data.size());
	VHAL_CHECK(message.IsOk());
	VHAL_CHECK_EQ(message.Value(), 16U);
	VHAL_CHECK(SameBytes(std::span<const uint8>(buffer), icmpEchoRequest));
}


// Destination Unreachable keeps its four unused bytes at zero, and its data starts at byte 8: the vector's data is placed after the header.
static void IcmpDestinationUnreachableHeaderMatchesTheVector() {
	Result<TcpIp::IcmpPacket> decoded = TcpIp::IcmpPacket::Decode(icmpDestinationUnreachable);
	VHAL_CHECK(decoded.IsOk());

	std::array<uint8, 36> buffer{};
	std::fill(buffer.begin(), buffer.end(), 0xAAU);
	std::copy(decoded.Value().data.begin(), decoded.Value().data.end(), buffer.begin() + TcpIp::IcmpPacket::echoHeaderSize);

	Result<std::size_t> message = decoded.Value().EncodeHeader(buffer, decoded.Value().data.size());
	VHAL_CHECK(message.IsOk());
	VHAL_CHECK(SameBytes(std::span<const uint8>(buffer), icmpDestinationUnreachable));
}


// The ICMP header of a short buffer is refused with bufferOverflow, and the buffer is left as it was.
static void IcmpHeaderRefusesAShortBufferAndWritesNothing() {
	TcpIp::IcmpPacket message;
	message.type = TcpIp::IcmpPacket::typeEchoReply;
	std::array<uint8, 9> buffer{};
	std::fill(buffer.begin(), buffer.end(), 0xAAU);

	VHAL_CHECK_EQ(message.EncodeHeader(buffer, 2U).Error(), ResultStatus::bufferOverflow);
	VHAL_CHECK_EQ(buffer[0], 0xAAU);
}


// The UDP datagram: the data "hi" is placed at the header's offset, and the header and the pseudo-header checksum are written around it.
static void UdpHeaderMatchesTheVector() {
	TcpIp::UdpPacket datagram;
	datagram.sourcePort = 5000;
	datagram.destinationPort = 53;

	std::array<uint8, 10> buffer{};
	buffer[8] = 0x68;
	buffer[9] = 0x69;

	Result<std::size_t> size = datagram.EncodeHeader(Ipv4Address(10, 0, 0, 1), Ipv4Address(10, 0, 0, 2), buffer, 2U);
	VHAL_CHECK(size.IsOk());
	VHAL_CHECK_EQ(size.Value(), 10U);
	VHAL_CHECK(SameBytes(std::span<const uint8>(buffer), udpDatagram));
}


// A datagram above 65535 bytes is refused with outOfRange, and a buffer too short for it with bufferOverflow, both before anything is written.
static void UdpHeaderRefusesWhatItCannotWrite() {
	TcpIp::UdpPacket datagram;
	std::array<uint8, 9> buffer{};
	std::fill(buffer.begin(), buffer.end(), 0xAAU);

	VHAL_CHECK_EQ(datagram.EncodeHeader(Ipv4Address(10, 0, 0, 1), Ipv4Address(10, 0, 0, 2), buffer, 65528U).Error(), ResultStatus::outOfRange);
	VHAL_CHECK_EQ(datagram.EncodeHeader(Ipv4Address(10, 0, 0, 1), Ipv4Address(10, 0, 0, 2), buffer, 2U).Error(), ResultStatus::bufferOverflow);
	VHAL_CHECK_EQ(buffer[0], 0xAAU);
}


int main() {
	EthernetHeaderWritesThePadding();
	EthernetHeaderRefusesAShortBufferAndWritesNothing();
	Ipv4HeaderMatchesTheCapturedDatagram();
	Ipv4HeaderOfAFirstFragmentMatchesTheVector();
	Ipv4HeaderRefusesWhatItCannotWrite();
	IcmpEchoHeaderMatchesTheVector();
	IcmpDestinationUnreachableHeaderMatchesTheVector();
	IcmpHeaderRefusesAShortBufferAndWritesNothing();
	UdpHeaderMatchesTheVector();
	UdpHeaderRefusesWhatItCannotWrite();
	return VhalCheck::Finish("TestHeaderEncoders");
}
