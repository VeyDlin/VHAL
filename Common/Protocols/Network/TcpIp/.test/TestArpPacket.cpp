#include "Vectors.h"
#include <VhalCheck.h>
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/TcpIp/ArpPacket.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>


// The ARP packet of RFC 826 for Ethernet and IPv4. The packets are the ones written by hand in Vectors.h.
using TcpIp::ArpPacket;


// The status of a Result: ok, or the error it holds.
template<typename T>
static ResultStatus StatusOf(const Result<T>& result) {
	if (result.IsOk()) {
		return ResultStatus::ok;
	}

	return result.Error();
}


static std::span<const uint8> ViewOf(const std::array<uint8, 28>& packet) {
	return std::span<const uint8>(packet.data(), packet.size());
}


// The request decodes to its operation, its sender and target, and it is not gratuitous.
static void DecodesARequest() {
	Result<ArpPacket> decoded = ArpPacket::Decode(ViewOf(TcpIpVectors::arpRequest));
	VHAL_CHECK_EQ(StatusOf(decoded), ResultStatus::ok);
	if (decoded.IsOk()) {
		const ArpPacket& value = decoded.Value();
		VHAL_CHECK_EQ(value.operation, ArpPacket::operationRequest);
		VHAL_CHECK(value.senderMacAddress == (MacAddress{ { 0x02, 0x00, 0x00, 0x00, 0x00, 0x0A } }));
		VHAL_CHECK(value.senderAddress == Ipv4Address(192, 168, 1, 10));
		VHAL_CHECK(value.targetMacAddress.IsZero());
		VHAL_CHECK(value.targetAddress == Ipv4Address(192, 168, 1, 1));
		VHAL_CHECK(!value.IsGratuitous());
	}
}


// The reply decodes to operation 2, with the sender and target swapped.
static void DecodesAReply() {
	Result<ArpPacket> decoded = ArpPacket::Decode(ViewOf(TcpIpVectors::arpReply));
	VHAL_CHECK_EQ(StatusOf(decoded), ResultStatus::ok);
	if (decoded.IsOk()) {
		const ArpPacket& value = decoded.Value();
		VHAL_CHECK_EQ(value.operation, ArpPacket::operationReply);
		VHAL_CHECK(value.senderMacAddress == (MacAddress{ { 0x02, 0x00, 0x00, 0x00, 0x00, 0x01 } }));
		VHAL_CHECK(value.senderAddress == Ipv4Address(192, 168, 1, 1));
		VHAL_CHECK(value.targetMacAddress == (MacAddress{ { 0x02, 0x00, 0x00, 0x00, 0x00, 0x0A } }));
		VHAL_CHECK(value.targetAddress == Ipv4Address(192, 168, 1, 10));
		VHAL_CHECK(!value.IsGratuitous());
	}
}


// A gratuitous ARP is accepted, and IsGratuitous reports it.
static void DecodesAndReportsAGratuitousArp() {
	Result<ArpPacket> decoded = ArpPacket::Decode(ViewOf(TcpIpVectors::arpGratuitous));
	VHAL_CHECK_EQ(StatusOf(decoded), ResultStatus::ok);
	if (decoded.IsOk()) {
		VHAL_CHECK(decoded.Value().IsGratuitous());
		VHAL_CHECK(decoded.Value().senderAddress == decoded.Value().targetAddress);
	}
}


// The packet is 28 bytes, and the Ethernet padding after it is ignored: the request in its 60-byte frame decodes to the same fields.
static void IgnoresTheBytesAfterThePacket() {
	std::span<const uint8> padded(TcpIpVectors::arpRequestFrame.data() + 14, 46);
	Result<ArpPacket> decoded = ArpPacket::Decode(padded);
	VHAL_CHECK_EQ(StatusOf(decoded), ResultStatus::ok);
	if (decoded.IsOk()) {
		VHAL_CHECK_EQ(decoded.Value().operation, ArpPacket::operationRequest);
	}
}


// The request, the reply and the gratuitous packet encode to their bytes exactly.
static void EncodesTheCapturedPacketsByteExact() {
	Result<ArpPacket> request = ArpPacket::Decode(ViewOf(TcpIpVectors::arpRequest));
	VHAL_CHECK_EQ(StatusOf(request), ResultStatus::ok);
	if (request.IsOk()) {
		std::array<uint8, 28> buffer{};
		Result<std::size_t> written = request.Value().Encode(buffer);
		VHAL_CHECK_EQ(StatusOf(written), ResultStatus::ok);
		VHAL_CHECK_EQ(written.Value(), 28);
		VHAL_CHECK(buffer == TcpIpVectors::arpRequest);
	}

	Result<ArpPacket> reply = ArpPacket::Decode(ViewOf(TcpIpVectors::arpReply));
	VHAL_CHECK_EQ(StatusOf(reply), ResultStatus::ok);
	if (reply.IsOk()) {
		std::array<uint8, 28> buffer{};
		VHAL_CHECK_EQ(StatusOf(reply.Value().Encode(buffer)), ResultStatus::ok);
		VHAL_CHECK(buffer == TcpIpVectors::arpReply);
	}

	Result<ArpPacket> gratuitous = ArpPacket::Decode(ViewOf(TcpIpVectors::arpGratuitous));
	VHAL_CHECK_EQ(StatusOf(gratuitous), ResultStatus::ok);
	if (gratuitous.IsOk()) {
		std::array<uint8, 28> buffer{};
		VHAL_CHECK_EQ(StatusOf(gratuitous.Value().Encode(buffer)), ResultStatus::ok);
		VHAL_CHECK(buffer == TcpIpVectors::arpGratuitous);
	}
}


// A packet shorter than 28 bytes is refused with invalidData.
static void RefusesAShortPacket() {
	std::array<uint8, 27> shortPacket{};
	for (std::size_t index = 0; index < shortPacket.size(); index++) {
		shortPacket[index] = TcpIpVectors::arpRequest[index];
	}

	VHAL_CHECK_EQ(StatusOf(ArpPacket::Decode(shortPacket)), ResultStatus::invalidData);
}


// Any hardware type other than Ethernet, here 6 (IEEE 802), is refused with notSupported.
static void RefusesAnotherHardwareType() {
	std::array<uint8, 28> packet = TcpIpVectors::arpRequest;
	packet[1] = 0x06;
	VHAL_CHECK_EQ(StatusOf(ArpPacket::Decode(packet)), ResultStatus::notSupported);
}


// Any protocol type other than IPv4, here 0x86DD (IPv6), is refused with notSupported.
static void RefusesAnotherProtocolType() {
	std::array<uint8, 28> packet = TcpIpVectors::arpRequest;
	packet[2] = 0x86;
	packet[3] = 0xDD;
	VHAL_CHECK_EQ(StatusOf(ArpPacket::Decode(packet)), ResultStatus::notSupported);
}


// Any other hardware or protocol length is refused with notSupported: 8 for the hardware, 16 for the protocol.
static void RefusesOtherLengths() {
	std::array<uint8, 28> packet = TcpIpVectors::arpRequest;
	packet[4] = 8;
	VHAL_CHECK_EQ(StatusOf(ArpPacket::Decode(packet)), ResultStatus::notSupported);

	packet = TcpIpVectors::arpRequest;
	packet[5] = 16;
	VHAL_CHECK_EQ(StatusOf(ArpPacket::Decode(packet)), ResultStatus::notSupported);
}


// An operation other than request or reply, here 3 (RARP request), is refused with notSupported, when decoded and when encoded.
static void RefusesAnotherOperation() {
	std::array<uint8, 28> packet = TcpIpVectors::arpRequest;
	packet[7] = 0x03;
	VHAL_CHECK_EQ(StatusOf(ArpPacket::Decode(packet)), ResultStatus::notSupported);

	ArpPacket other;
	other.operation = 3;
	std::array<uint8, 28> buffer{};
	VHAL_CHECK_EQ(StatusOf(other.Encode(buffer)), ResultStatus::notSupported);
	std::array<uint8, 28> untouched{};
	VHAL_CHECK(buffer == untouched);
}


// A buffer shorter than 28 bytes returns bufferOverflow and is not written.
static void EncodeRefusesAShortBufferAndWritesNothing() {
	Result<ArpPacket> request = ArpPacket::Decode(ViewOf(TcpIpVectors::arpRequest));
	VHAL_CHECK_EQ(StatusOf(request), ResultStatus::ok);
	if (request.IsOk()) {
		std::array<uint8, 27> buffer{};
		for (uint8& byte : buffer) {
			byte = 0xEE;
		}

		VHAL_CHECK_EQ(StatusOf(request.Value().Encode(buffer)), ResultStatus::bufferOverflow);
		VHAL_CHECK(buffer[0] == 0xEE && buffer[26] == 0xEE);
	}
}


int main() {
	DecodesARequest();
	DecodesAReply();
	DecodesAndReportsAGratuitousArp();
	IgnoresTheBytesAfterThePacket();
	EncodesTheCapturedPacketsByteExact();
	RefusesAShortPacket();
	RefusesAnotherHardwareType();
	RefusesAnotherProtocolType();
	RefusesOtherLengths();
	RefusesAnotherOperation();
	EncodeRefusesAShortBufferAndWritesNothing();
	return VhalCheck::Finish("TestArpPacket");
}
