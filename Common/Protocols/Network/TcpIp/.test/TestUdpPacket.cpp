#include "Vectors.h"
#include <VhalCheck.h>
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/TcpIp/UdpPacket.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>


// The UDP datagram of RFC 768, with the IPv4 pseudo-header. The datagrams are the ones written by hand in Vectors.h, with the checksums
// computed by hand there.
using TcpIp::UdpPacket;


// The status of a Result: ok, or the error it holds.
template<typename T>
static ResultStatus StatusOf(const Result<T>& result) {
	if (result.IsOk()) {
		return ResultStatus::ok;
	}

	return result.Error();
}


static const Ipv4Address sourceAddress(10, 0, 0, 1);
static const Ipv4Address destinationAddress(10, 0, 0, 2);


// The datagram decodes to its ports, its length, its checksum, and the data "hi", a view into the datagram. The checksum verifies with the
// pseudo-header.
static void DecodesACapturedDatagram() {
	std::span<const uint8> datagram(TcpIpVectors::udpDatagram.data(), TcpIpVectors::udpDatagram.size());
	Result<UdpPacket> decoded = UdpPacket::Decode(sourceAddress, destinationAddress, datagram);
	VHAL_CHECK_EQ(StatusOf(decoded), ResultStatus::ok);
	if (decoded.IsOk()) {
		const UdpPacket& value = decoded.Value();
		VHAL_CHECK_EQ(value.sourcePort, 5000);
		VHAL_CHECK_EQ(value.destinationPort, 53);
		VHAL_CHECK_EQ(value.length, 10);
		VHAL_CHECK_EQ(value.checksum, 0x6FB1);
		VHAL_CHECK_EQ(value.data.size(), 2);
		VHAL_CHECK(value.data[0] == 0x68 && value.data[1] == 0x69);
		VHAL_CHECK(value.data.data() == datagram.data() + 8);
	}
}


// The length cuts the IP payload: two bytes after the datagram are not data.
static void IgnoresBytesPastTheLength() {
	std::array<uint8, 12> padded = { 0x13, 0x88, 0x00, 0x35, 0x00, 0x0A, 0x6F, 0xB1, 0x68, 0x69, 0xEE, 0xEE };
	Result<UdpPacket> decoded = UdpPacket::Decode(sourceAddress, destinationAddress, padded);
	VHAL_CHECK_EQ(StatusOf(decoded), ResultStatus::ok);
	if (decoded.IsOk()) {
		VHAL_CHECK_EQ(decoded.Value().data.size(), 2);
	}
}


// A checksum of zero means that none was computed, so the datagram is accepted without a check: the pseudo-header is not needed to verify
// it, and a different destination still decodes.
static void AcceptsAZeroChecksumAsNoChecksum() {
	std::span<const uint8> datagram(TcpIpVectors::udpDatagramWithoutChecksum.data(), TcpIpVectors::udpDatagramWithoutChecksum.size());
	Result<UdpPacket> decoded = UdpPacket::Decode(sourceAddress, destinationAddress, datagram);
	VHAL_CHECK_EQ(StatusOf(decoded), ResultStatus::ok);
	if (decoded.IsOk()) {
		VHAL_CHECK_EQ(decoded.Value().checksum, 0);
		VHAL_CHECK_EQ(decoded.Value().data.size(), 2);
	}

	Result<UdpPacket> otherDestination = UdpPacket::Decode(sourceAddress, Ipv4Address(10, 0, 0, 9), datagram);
	VHAL_CHECK_EQ(StatusOf(otherDestination), ResultStatus::ok);
}


// The datagram encodes byte-exact against its vector, with the checksum 6FB1 that the encoder computes.
static void EncodesTheCapturedDatagramByteExact() {
	std::span<const uint8> data(TcpIpVectors::udpDatagram.data() + 8, 2);
	UdpPacket packet;
	packet.sourcePort = 5000;
	packet.destinationPort = 53;
	packet.data = data;

	std::array<uint8, 10> buffer{};
	Result<std::size_t> written = packet.Encode(sourceAddress, destinationAddress, buffer);
	VHAL_CHECK_EQ(StatusOf(written), ResultStatus::ok);
	VHAL_CHECK_EQ(written.Value(), 10);
	VHAL_CHECK(buffer == TcpIpVectors::udpDatagram);
}


// The data D8 1A gives a computed checksum of zero, which is sent as 0xFFFF. The receiver accepts the datagram.
static void SendsAComputedZeroChecksumAsFfff() {
	std::span<const uint8> data(TcpIpVectors::udpComputedZeroDatagram.data() + 8, 2);
	UdpPacket packet;
	packet.sourcePort = 5000;
	packet.destinationPort = 53;
	packet.data = data;

	std::array<uint8, 10> buffer{};
	VHAL_CHECK_EQ(StatusOf(packet.Encode(sourceAddress, destinationAddress, buffer)), ResultStatus::ok);
	VHAL_CHECK(buffer == TcpIpVectors::udpComputedZeroAsSent);

	std::span<const uint8> sent(TcpIpVectors::udpComputedZeroAsSent.data(), TcpIpVectors::udpComputedZeroAsSent.size());
	Result<UdpPacket> decoded = UdpPacket::Decode(sourceAddress, destinationAddress, sent);
	VHAL_CHECK_EQ(StatusOf(decoded), ResultStatus::ok);
	if (decoded.IsOk()) {
		VHAL_CHECK_EQ(decoded.Value().checksum, 0xFFFF);
	}
}


// A datagram shorter than the 8-byte header is refused with invalidData.
static void RefusesAShortDatagram() {
	std::array<uint8, 7> shortDatagram = { 0x13, 0x88, 0x00, 0x35, 0x00, 0x0A, 0x00 };
	VHAL_CHECK_EQ(StatusOf(UdpPacket::Decode(sourceAddress, destinationAddress, shortDatagram)), ResultStatus::invalidData);
}


// A length below 8 is refused with invalidData, here 7 in an 8-byte datagram.
static void RefusesALengthBelowTheHeader() {
	std::array<uint8, 10> datagram = TcpIpVectors::udpDatagram;
	datagram[5] = 0x07;
	VHAL_CHECK_EQ(StatusOf(UdpPacket::Decode(sourceAddress, destinationAddress, datagram)), ResultStatus::invalidData);
}


// A length above the IP payload is refused with invalidData: 11 for a 10-byte payload.
static void RefusesALengthAboveThePayload() {
	std::array<uint8, 10> datagram = TcpIpVectors::udpDatagram;
	datagram[5] = 0x0B;
	VHAL_CHECK_EQ(StatusOf(UdpPacket::Decode(sourceAddress, destinationAddress, datagram)), ResultStatus::invalidData);
}


// A checksum that does not verify is refused with checksumMismatch: here the data changes and the checksum does not.
static void RefusesABadChecksum() {
	std::array<uint8, 10> datagram = TcpIpVectors::udpDatagram;
	datagram[9] = 0x6A;
	VHAL_CHECK_EQ(StatusOf(UdpPacket::Decode(sourceAddress, destinationAddress, datagram)), ResultStatus::checksumMismatch);
}


// The pseudo-header is in the checksum: the same datagram with another destination address fails the check.
static void RefusesADifferentPseudoHeaderAddress() {
	std::span<const uint8> datagram(TcpIpVectors::udpDatagram.data(), TcpIpVectors::udpDatagram.size());
	VHAL_CHECK_EQ(StatusOf(UdpPacket::Decode(sourceAddress, Ipv4Address(10, 0, 0, 9), datagram)), ResultStatus::checksumMismatch);
}


// A datagram longer than 65535 bytes is refused with outOfRange: 8 + 65528 = 65536. A buffer too short for the datagram returns
// bufferOverflow and is not written.
static void EncodeRefusesOversizedAndShortBuffers() {
	static std::array<uint8, 65528> hugeData{};
	UdpPacket packet;
	packet.data = hugeData;

	static std::array<uint8, 65536> buffer{};
	VHAL_CHECK_EQ(StatusOf(packet.Encode(sourceAddress, destinationAddress, buffer)), ResultStatus::outOfRange);

	UdpPacket small;
	std::span<const uint8> data(TcpIpVectors::udpDatagram.data() + 8, 2);
	small.data = data;
	std::array<uint8, 9> shortBuffer{};
	for (uint8& byte : shortBuffer) {
		byte = 0xEE;
	}

	VHAL_CHECK_EQ(StatusOf(small.Encode(sourceAddress, destinationAddress, shortBuffer)), ResultStatus::bufferOverflow);
	VHAL_CHECK(shortBuffer[0] == 0xEE && shortBuffer[8] == 0xEE);
}


int main() {
	DecodesACapturedDatagram();
	IgnoresBytesPastTheLength();
	AcceptsAZeroChecksumAsNoChecksum();
	EncodesTheCapturedDatagramByteExact();
	SendsAComputedZeroChecksumAsFfff();
	RefusesAShortDatagram();
	RefusesALengthBelowTheHeader();
	RefusesALengthAboveThePayload();
	RefusesABadChecksum();
	RefusesADifferentPseudoHeaderAddress();
	EncodeRefusesOversizedAndShortBuffers();
	return VhalCheck::Finish("TestUdpPacket");
}
