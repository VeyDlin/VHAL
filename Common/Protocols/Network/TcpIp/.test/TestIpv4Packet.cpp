#include "Vectors.h"
#include <VhalCheck.h>
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/TcpIp/Ipv4Packet.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>


// The IPv4 datagram of RFC 791 section 3.1. The datagrams are the ones written by hand in Vectors.h.
using TcpIp::Ipv4Packet;


// The status of a Result: ok, or the error it holds.
template<typename T>
static ResultStatus StatusOf(const Result<T>& result) {
	if (result.IsOk()) {
		return ResultStatus::ok;
	}

	return result.Error();
}


static std::span<const uint8> ViewOf(const std::array<uint8, 36>& datagram) {
	return std::span<const uint8>(datagram.data(), datagram.size());
}


// The echo datagram decodes to its header fields, and its payload is the 16-byte ICMP message after the 20-byte header.
static void DecodesACapturedDatagram() {
	Result<Ipv4Packet> decoded = Ipv4Packet::Decode(ViewOf(TcpIpVectors::ipv4EchoDatagram));
	VHAL_CHECK_EQ(StatusOf(decoded), ResultStatus::ok);
	if (decoded.IsOk()) {
		const Ipv4Packet& value = decoded.Value();
		VHAL_CHECK_EQ(value.identification, 0x1C46);
		VHAL_CHECK(value.dontFragment);
		VHAL_CHECK(!value.moreFragments);
		VHAL_CHECK_EQ(value.fragmentOffset, 0);
		VHAL_CHECK_EQ(value.timeToLive, 64);
		VHAL_CHECK_EQ(value.protocol, Ipv4Packet::protocolIcmp);
		VHAL_CHECK(value.source == Ipv4Address(192, 168, 1, 10));
		VHAL_CHECK(value.destination == Ipv4Address(192, 168, 1, 1));
		VHAL_CHECK(value.options.empty());
		VHAL_CHECK(!value.IsFragment());
		VHAL_CHECK_EQ(value.payload.size(), 16);
		VHAL_CHECK(value.payload.data() == TcpIpVectors::ipv4EchoDatagram.data() + 20);
	}
}


// The datagram in its Ethernet frame has 10 bytes of padding after the 36-byte datagram. The payload from the frame is 46 bytes, and the
// IPv4 total length cuts it to the 16 bytes of the ICMP message: the padding is not payload.
static void IgnoresEthernetPaddingPastTheTotalLength() {
	std::span<const uint8> framePayload(TcpIpVectors::ethernetEchoFrame.data() + 14, 46);
	Result<Ipv4Packet> decoded = Ipv4Packet::Decode(framePayload);
	VHAL_CHECK_EQ(StatusOf(decoded), ResultStatus::ok);
	if (decoded.IsOk()) {
		VHAL_CHECK_EQ(decoded.Value().payload.size(), 16);
		VHAL_CHECK_EQ(decoded.Value().payload[15], 0x68);
	}
}


// IHL 6: the 4 option bytes are a view of the header, and the payload starts after them.
static void DecodesAHeaderWithOptions() {
	std::span<const uint8> datagram(TcpIpVectors::ipv4OptionsDatagram.data(), TcpIpVectors::ipv4OptionsDatagram.size());
	Result<Ipv4Packet> decoded = Ipv4Packet::Decode(datagram);
	VHAL_CHECK_EQ(StatusOf(decoded), ResultStatus::ok);
	if (decoded.IsOk()) {
		const Ipv4Packet& value = decoded.Value();
		VHAL_CHECK_EQ(value.protocol, Ipv4Packet::protocolUdp);
		VHAL_CHECK_EQ(value.options.size(), 4);
		VHAL_CHECK(value.options[0] == 0x01 && value.options[1] == 0x01 && value.options[2] == 0x01 && value.options[3] == 0x00);
		VHAL_CHECK(value.options.data() == datagram.data() + 20);
		VHAL_CHECK_EQ(value.payload.size(), 4);
		VHAL_CHECK(value.payload[0] == 0xDE && value.payload[3] == 0xEF);
	}
}


// The first fragment has MF set and offset 0, and it is a fragment. The later fragment has MF clear and offset 1, and it is a fragment too.
static void DecodesAFragmentedDatagram() {
	std::span<const uint8> first(TcpIpVectors::ipv4FirstFragment.data(), TcpIpVectors::ipv4FirstFragment.size());
	Result<Ipv4Packet> firstDecoded = Ipv4Packet::Decode(first);
	VHAL_CHECK_EQ(StatusOf(firstDecoded), ResultStatus::ok);
	if (firstDecoded.IsOk()) {
		VHAL_CHECK(firstDecoded.Value().moreFragments);
		VHAL_CHECK_EQ(firstDecoded.Value().fragmentOffset, 0);
		VHAL_CHECK(firstDecoded.Value().IsFragment());
		VHAL_CHECK_EQ(firstDecoded.Value().identification, 7);
	}

	std::span<const uint8> later(TcpIpVectors::ipv4LaterFragment.data(), TcpIpVectors::ipv4LaterFragment.size());
	Result<Ipv4Packet> laterDecoded = Ipv4Packet::Decode(later);
	VHAL_CHECK_EQ(StatusOf(laterDecoded), ResultStatus::ok);
	if (laterDecoded.IsOk()) {
		VHAL_CHECK(!laterDecoded.Value().moreFragments);
		VHAL_CHECK_EQ(laterDecoded.Value().fragmentOffset, 1);
		VHAL_CHECK(laterDecoded.Value().IsFragment());
	}
}


// The whole datagram, not a fragment, is not a fragment.
static void AWholeDatagramIsNotAFragment() {
	Result<Ipv4Packet> decoded = Ipv4Packet::Decode(ViewOf(TcpIpVectors::ipv4EchoDatagram));
	VHAL_CHECK_EQ(StatusOf(decoded), ResultStatus::ok);
	if (decoded.IsOk()) {
		VHAL_CHECK(!decoded.Value().IsFragment());
	}
}


// The echo datagram encodes byte-exact against its vector, with IHL 5 and the checksum 9B37 that the encoder computes.
static void EncodesTheCapturedDatagramByteExact() {
	std::span<const uint8> payload(TcpIpVectors::ipv4EchoDatagram.data() + 20, 16);
	Ipv4Packet packet;
	packet.identification = 0x1C46;
	packet.dontFragment = true;
	packet.timeToLive = 64;
	packet.protocol = Ipv4Packet::protocolIcmp;
	packet.source = Ipv4Address(192, 168, 1, 10);
	packet.destination = Ipv4Address(192, 168, 1, 1);
	packet.payload = payload;

	std::array<uint8, 36> buffer{};
	Result<std::size_t> written = packet.Encode(buffer);
	VHAL_CHECK_EQ(StatusOf(written), ResultStatus::ok);
	VHAL_CHECK_EQ(written.Value(), 36);
	VHAL_CHECK(buffer == TcpIpVectors::ipv4EchoDatagram);
}


// The first fragment and the later fragment encode byte-exact against their vectors, with the flags and the offset set from the fields.
static void EncodesTheFragmentsByteExact() {
	std::span<const uint8> payload(TcpIpVectors::ipv4FirstFragment.data() + 20, 4);
	Ipv4Packet first;
	first.identification = 7;
	first.moreFragments = true;
	first.timeToLive = 64;
	first.protocol = Ipv4Packet::protocolUdp;
	first.source = Ipv4Address(10, 0, 0, 1);
	first.destination = Ipv4Address(10, 0, 0, 2);
	first.payload = payload;

	std::array<uint8, 24> firstBuffer{};
	VHAL_CHECK_EQ(StatusOf(first.Encode(firstBuffer)), ResultStatus::ok);
	VHAL_CHECK(firstBuffer == TcpIpVectors::ipv4FirstFragment);

	Ipv4Packet later = first;
	later.moreFragments = false;
	later.fragmentOffset = 1;

	std::array<uint8, 24> laterBuffer{};
	VHAL_CHECK_EQ(StatusOf(later.Encode(laterBuffer)), ResultStatus::ok);
	VHAL_CHECK(laterBuffer == TcpIpVectors::ipv4LaterFragment);
}


// The datagram with options decodes; Encode refuses options it cannot write, with notSupported.
static void EncodeRefusesOptions() {
	std::span<const uint8> options(TcpIpVectors::ipv4OptionsDatagram.data() + 20, 4);
	Ipv4Packet packet;
	packet.options = options;

	std::array<uint8, 64> buffer{};
	VHAL_CHECK_EQ(StatusOf(packet.Encode(buffer)), ResultStatus::notSupported);
}


// A header shorter than 20 bytes is refused with invalidData.
static void RefusesAShortHeader() {
	std::array<uint8, 19> shortDatagram{};
	for (std::size_t index = 0; index < shortDatagram.size(); index++) {
		shortDatagram[index] = TcpIpVectors::ipv4EchoDatagram[index];
	}

	VHAL_CHECK_EQ(StatusOf(Ipv4Packet::Decode(shortDatagram)), ResultStatus::invalidData);
}


// A version other than 4, here 6, is refused with notSupported. The checksum is not reached.
static void RefusesAnotherVersion() {
	std::array<uint8, 36> datagram = TcpIpVectors::ipv4EchoDatagram;
	datagram[0] = 0x65;
	VHAL_CHECK_EQ(StatusOf(Ipv4Packet::Decode(datagram)), ResultStatus::notSupported);
}


// A header length of fewer than five words, here four, is refused with invalidData.
static void RefusesAHeaderLengthBelowFiveWords() {
	std::array<uint8, 36> datagram = TcpIpVectors::ipv4EchoDatagram;
	datagram[0] = 0x44;
	VHAL_CHECK_EQ(StatusOf(Ipv4Packet::Decode(datagram)), ResultStatus::invalidData);
}


// A header length that does not fit the data is refused with invalidData: 60 bytes of header in 36 bytes of data.
static void RefusesAHeaderLongerThanTheData() {
	std::array<uint8, 36> datagram = TcpIpVectors::ipv4EchoDatagram;
	datagram[0] = 0x4F;
	VHAL_CHECK_EQ(StatusOf(Ipv4Packet::Decode(datagram)), ResultStatus::invalidData);
}


// A total length below the header length, here 19, is refused with invalidData.
static void RefusesATotalLengthBelowTheHeader() {
	std::array<uint8, 36> datagram = TcpIpVectors::ipv4EchoDatagram;
	datagram[2] = 0x00;
	datagram[3] = 0x13;
	VHAL_CHECK_EQ(StatusOf(Ipv4Packet::Decode(datagram)), ResultStatus::invalidData);
}


// A total length above the data, here 37 for 36 bytes, is refused with invalidData: the datagram is cut short.
static void RefusesATotalLengthAboveTheData() {
	std::array<uint8, 36> datagram = TcpIpVectors::ipv4EchoDatagram;
	datagram[2] = 0x00;
	datagram[3] = 0x25;
	VHAL_CHECK_EQ(StatusOf(Ipv4Packet::Decode(datagram)), ResultStatus::invalidData);
}


// A header whose checksum does not verify is refused with checksumMismatch: here the TTL is changed and the checksum is not.
static void RefusesABadHeaderChecksum() {
	std::array<uint8, 36> datagram = TcpIpVectors::ipv4EchoDatagram;
	datagram[8] = 0x3F;
	VHAL_CHECK_EQ(StatusOf(Ipv4Packet::Decode(datagram)), ResultStatus::checksumMismatch);
}


// A payload of 65516 bytes makes a datagram of 65536 bytes, one over the largest total length: Encode refuses it with outOfRange.
static void EncodeRefusesAnOversizedDatagram() {
	static std::array<uint8, 65516> hugePayload{};
	Ipv4Packet packet;
	packet.protocol = Ipv4Packet::protocolUdp;
	packet.payload = hugePayload;

	static std::array<uint8, 65535> buffer{};
	VHAL_CHECK_EQ(StatusOf(packet.Encode(buffer)), ResultStatus::outOfRange);

	std::span<const uint8> justFits(hugePayload.data(), 65515);
	packet.payload = justFits;
	VHAL_CHECK_EQ(StatusOf(packet.Encode(buffer)), ResultStatus::ok);
}


// A fragment offset above 0x1FFF is refused with outOfRange, and a buffer shorter than the datagram with bufferOverflow, with nothing written.
static void EncodeRefusesAnOffsetAboveTheFieldAndAShortBuffer() {
	Ipv4Packet packet;
	packet.fragmentOffset = 0x2000;
	std::array<uint8, 40> buffer{};
	VHAL_CHECK_EQ(StatusOf(packet.Encode(buffer)), ResultStatus::outOfRange);

	packet.fragmentOffset = 0;
	std::span<const uint8> payload(TcpIpVectors::ipv4EchoDatagram.data() + 20, 16);
	packet.payload = payload;

	std::array<uint8, 35> shortBuffer{};
	for (uint8& byte : shortBuffer) {
		byte = 0xEE;
	}

	VHAL_CHECK_EQ(StatusOf(packet.Encode(shortBuffer)), ResultStatus::bufferOverflow);
	VHAL_CHECK(shortBuffer[0] == 0xEE && shortBuffer[34] == 0xEE);
}


int main() {
	DecodesACapturedDatagram();
	IgnoresEthernetPaddingPastTheTotalLength();
	DecodesAHeaderWithOptions();
	DecodesAFragmentedDatagram();
	AWholeDatagramIsNotAFragment();
	EncodesTheCapturedDatagramByteExact();
	EncodesTheFragmentsByteExact();
	EncodeRefusesOptions();
	RefusesAShortHeader();
	RefusesAnotherVersion();
	RefusesAHeaderLengthBelowFiveWords();
	RefusesAHeaderLongerThanTheData();
	RefusesATotalLengthBelowTheHeader();
	RefusesATotalLengthAboveTheData();
	RefusesABadHeaderChecksum();
	EncodeRefusesAnOversizedDatagram();
	EncodeRefusesAnOffsetAboveTheFieldAndAShortBuffer();
	return VhalCheck::Finish("TestIpv4Packet");
}
