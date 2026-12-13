#pragma once
// The helpers of the interface tests: the interface built on the simulated clock, a pair of hosts on two connected SimulatedLink ends, the
// byte checks of the frames that a link sent, and the hand-written ARP frames that a test injects. Each test file includes this header and
// has its own main(), so every test program has its own clock and its own links.
#include "InterfaceVectors.h"
#include "SimulatedLink.h"
#include "Vectors.h"
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdio>
#include <span>


namespace InterfaceTest {


// The hosts of the tests. A is 02:00:00:00:00:0A at 192.168.1.10 and B is 02:00:00:00:00:0B at 192.168.1.1, both on 255.255.255.0.
inline constexpr MacAddress macA{ { 0x02, 0x00, 0x00, 0x00, 0x00, 0x0A } };
inline constexpr MacAddress macB{ { 0x02, 0x00, 0x00, 0x00, 0x00, 0x0B } };
inline constexpr MacAddress macX{ { 0x02, 0x00, 0x00, 0x00, 0x00, 0x32 } };
inline constexpr Ipv4Address addressA(192, 168, 1, 10);
inline constexpr Ipv4Address addressB(192, 168, 1, 1);
inline constexpr Ipv4Address addressX(192, 168, 1, 50);
inline constexpr Ipv4Address netmask24(255, 255, 255, 0);
inline constexpr Ipv4Address noAddress{};

// The protocol number of ICMP in the IPv4 header (RFC 791 section 3.1).
inline constexpr uint8 protocolIcmp = 1;


// The builder of the tests, on the simulated clock. It is a named function, not a lambda, because the class Host below is declared in a header:
// a lambda in a header gives the class an internal-linkage base, which GCC refuses under -Werror.
inline constexpr auto BuildTestInterface() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>();
}


// The interface of the tests.
using InterfaceType = TcpIp::Interface<&BuildTestInterface>;


// The interface with SendIpv4 made public, so that a test can send a datagram the way a protocol module does.
class Host : public InterfaceType {
public:
	using InterfaceType::InterfaceType;
	using InterfaceType::SendIpv4;
};


// Two hosts, A and B, on the two ends of one simulated wire. Both links are up. Neither host has an address until a test sets one.
class HostPair {
public:
	SimulatedLink linkA{ macA };
	SimulatedLink linkB{ macB };
	Host a{ linkA };
	Host b{ linkB };


	HostPair() {
		SimulatedLink::Connect(linkA, linkB);
		linkA.SetUp(true);
		linkB.SetUp(true);
	}
};


// The ICMP message of an echo request with identifier 0x1234, sequence 1 and the data "abcdefgh": the payload of the echo frames.
inline std::span<const uint8> EchoRequestMessage() {
	return std::span<const uint8>(TcpIpVectors::icmpEchoRequest.data(), TcpIpVectors::icmpEchoRequest.size());
}


// The ICMP message of an echo request with sequence 2, which is the message of echoRequestAToB2 after its 34 bytes of headers.
inline std::span<const uint8> EchoRequestTwoMessage() {
	return std::span<const uint8>(TcpIpInterfaceVectors::echoRequestAToB2.data() + 34, 16);
}


// True when the frame has the bytes of expected. The size must match too.
template <std::size_t N>
inline bool SameBytes(std::span<const uint8> actual, const std::array<uint8, N>& expected) {
	return actual.size() == N && std::equal(actual.begin(), actual.end(), expected.begin());
}


// Checks that frame number index that the link sent is expected, byte for byte. label names the frame in the failure message.
template <std::size_t N>
inline void ExpectSent(const char* label, const SimulatedLink& link, std::size_t index, const std::array<uint8, N>& expected) {
	bool same = SameBytes(link.SentFrame(index), expected);
	if (!same) {
		std::fprintf(stderr, "%s: sent frame %zu of the link differs from the expected bytes\n", label, index);
	}

	VhalCheck::ExpectTrue(same, __FILE__, __LINE__, label);
}


// The EtherType of a frame, from bytes 12 and 13.
inline uint16 EtherTypeOf(std::span<const uint8> frame) {
	return static_cast<uint16>((static_cast<uint16>(frame[12]) << 8U) | static_cast<uint16>(frame[13]));
}


// The destination MAC address of a frame, from bytes 0 to 5.
inline MacAddress DestinationOf(std::span<const uint8> frame) {
	MacAddress result;
	std::copy(frame.begin(), frame.begin() + MacAddress::size, result.bytes);
	return result;
}


// Writes an ARP reply of 60 bytes into a buffer, from sender to target, by the offsets of RFC 826. The frame is padded with zeros.
inline std::array<uint8, 60> ArpReplyFrame(MacAddress sender, Ipv4Address senderAddress, MacAddress target, Ipv4Address targetAddress) {
	std::array<uint8, 60> frame{};
	std::copy(target.bytes, target.bytes + MacAddress::size, frame.begin());
	std::copy(sender.bytes, sender.bytes + MacAddress::size, frame.begin() + 6);
	frame[12] = 0x08;
	frame[13] = 0x06;
	frame[15] = 0x01;
	frame[16] = 0x08;
	frame[18] = 0x06;
	frame[19] = 0x04;
	frame[21] = 0x02;
	std::copy(sender.bytes, sender.bytes + MacAddress::size, frame.begin() + 22);
	std::copy(senderAddress.bytes, senderAddress.bytes + Ipv4Address::size, frame.begin() + 28);
	std::copy(target.bytes, target.bytes + MacAddress::size, frame.begin() + 32);
	std::copy(targetAddress.bytes, targetAddress.bytes + Ipv4Address::size, frame.begin() + 38);
	return frame;
}


// An echo request as a frame: the ICMP message of EchoRequestMessage() with identifier 0x1234 and sequence 1, in an IPv4 datagram with TTL 64,
// in an Ethernet frame padded to 60 bytes. The addresses are the caller's, so a test can send from any source.
inline std::array<uint8, 60> EchoRequestFrame(MacAddress sourceMac, Ipv4Address sourceAddress, MacAddress destinationMac, Ipv4Address destinationAddress) {
	const std::array<uint8, 8> echoData = { 0x61, 0x62, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68 };
	TcpIp::IcmpPacket request;
	request.type = TcpIp::IcmpPacket::typeEchoRequest;
	request.identifier = 0x1234;
	request.sequenceNumber = 1;
	request.data = echoData;
	std::array<uint8, 16> message{};
	static_cast<void>(request.Encode(message));

	TcpIp::Ipv4Packet datagram;
	datagram.identification = 0x1C46;
	datagram.dontFragment = true;
	datagram.timeToLive = 64;
	datagram.protocol = TcpIp::Ipv4Packet::protocolIcmp;
	datagram.source = sourceAddress;
	datagram.destination = destinationAddress;
	datagram.payload = message;
	std::array<uint8, 36> packet{};
	static_cast<void>(datagram.Encode(packet));

	TcpIp::EthernetFrame frame;
	frame.destination = destinationMac;
	frame.source = sourceMac;
	frame.etherType = TcpIp::EthernetFrame::etherTypeIpv4;
	frame.payload = packet;
	std::array<uint8, 60> bytes{};
	static_cast<void>(frame.Encode(bytes));
	return bytes;
}


// Lets each host take its waiting frames, twice, so that an answer to a frame of the first is taken by the second.
inline void Settle(Host& first, Host& second) {
	first.Poll();
	second.Poll();
	first.Poll();
	second.Poll();
}


}
