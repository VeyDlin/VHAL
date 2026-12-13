#include "InterfaceTestSupport.h"
#include <Protocols/Network/TcpIp/IcmpPacket.h>
#include <Protocols/Network/TcpIp/UdpPacket.h>
#include <Protocols/Network/TcpIp/UdpSocket.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <span>


// The UDP module of the interface (stage 1b-2) on a simulated wire. A datagram is checked byte for byte where its bytes are the point: the
// first one is hand-built, with its checksum worked out in the comment beside it. The frames that a test injects are built with the header
// encoders and the checksum they compute, except where the test forces a checksum. The counters are read back after each step.
using namespace InterfaceTest;
using TcpIp::UdpDatagram;
using TcpIp::UdpSocket;


namespace {


constexpr uint16 portA = 5000;
constexpr uint16 portB = 9000;
constexpr Ipv4Address group(224, 0, 0, 251);
constexpr MacAddress groupMac{ { 0x01, 0x00, 0x5E, 0x00, 0x00, 0xFB } };
constexpr MacAddress broadcastMac{ { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF } };
constexpr Ipv4Address limitedBroadcast(255, 255, 255, 255);


// The builders of the tests, on the simulated clock. Each one is a named function, as in InterfaceTestSupport.h.
inline constexpr auto BuildUdpInterface() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Udp(4).Statistics();
}


inline constexpr auto BuildSmallQueueInterface() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Udp(2, 40U).Statistics();
}


inline constexpr auto BuildMulticastInterface() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Udp(4).MulticastGroups(4).Statistics();
}


inline constexpr auto BuildNoUdpInterface() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Statistics();
}


using UdpInterfaceType = TcpIp::Interface<&BuildUdpInterface>;
using SmallQueueInterfaceType = TcpIp::Interface<&BuildSmallQueueInterface>;
using MulticastInterfaceType = TcpIp::Interface<&BuildMulticastInterface>;
using NoUdpInterfaceType = TcpIp::Interface<&BuildNoUdpInterface>;


// Two hosts on two connected ends of a simulated wire, both with the interface type of the test. Both links are up.
template <typename HostType>
class Pair {
public:
	SimulatedLink linkA{ macA };
	SimulatedLink linkB{ macB };
	HostType a{ linkA };
	HostType b{ linkB };


	Pair() {
		SimulatedLink::Connect(linkA, linkB);
		linkA.SetUp(true);
		linkB.SetUp(true);
	}
};


// The payload of the hand-built datagram: "hello".
constexpr std::array<uint8, 5> helloData = { 0x68, 0x65, 0x6C, 0x6C, 0x6F };


// Takes the status of an open: the handle when it is ok, and the test has failed when it is not.
UdpSocket Opened(Result<UdpSocket> opened) {
	VHAL_CHECK(opened.IsOk());
	return opened.Value();
}


// Writes an Ethernet frame with an IPv4 datagram that carries a UDP datagram, and returns its length. The IPv4 header comes from its encoder
// and the UDP header from its encoder, so the checksum is the one the codec computes, unless forceChecksum is set: then the checksum field gets
// forcedChecksum, whatever it is. The frame must hold 42 bytes plus the data. The data is copied in before the header is encoded.
std::size_t BuildUdpFrame(
	std::span<uint8> frame,
	MacAddress sourceMac,
	Ipv4Address sourceAddress,
	MacAddress destinationMac,
	Ipv4Address destinationAddress,
	uint16 sourcePort,
	uint16 destinationPort,
	std::span<const uint8> data,
	bool forceChecksum,
	uint16 forcedChecksum)
{
	std::span<uint8> udpArea = frame.subspan(34U);
	std::copy(data.begin(), data.end(), udpArea.begin() + 8);

	TcpIp::UdpPacket packet;
	packet.sourcePort = sourcePort;
	packet.destinationPort = destinationPort;
	Result<std::size_t> udpSize = packet.EncodeHeader(sourceAddress, destinationAddress, udpArea, data.size());
	if (udpSize.IsErr()) {
		return 0U;
	}

	if (forceChecksum) {
		udpArea[6] = static_cast<uint8>(forcedChecksum >> 8U);
		udpArea[7] = static_cast<uint8>(forcedChecksum & 0xFFU);
	}

	TcpIp::Ipv4Packet datagram;
	datagram.identification = 0x2000;
	datagram.dontFragment = true;
	datagram.timeToLive = 64;
	datagram.protocol = TcpIp::Ipv4Packet::protocolUdp;
	datagram.source = sourceAddress;
	datagram.destination = destinationAddress;
	Result<std::size_t> header = datagram.EncodeHeader(frame.subspan(14U), udpSize.Value());
	if (header.IsErr()) {
		return 0U;
	}

	std::copy(destinationMac.bytes, destinationMac.bytes + MacAddress::size, frame.begin());
	std::copy(sourceMac.bytes, sourceMac.bytes + MacAddress::size, frame.begin() + 6);
	frame[12] = 0x08U;
	frame[13] = 0x00U;
	return 34U + udpSize.Value();
}


// Each host takes its waiting frames, in turn, twice: the ARP exchange and the datagram that follows it both complete.
template <typename HostType>
void Exchange(HostType& first, HostType& second) {
	first.Poll();
	second.Poll();
	first.Poll();
	second.Poll();
}


// Gives both hosts their addresses on the subnet of the tests.
template <typename HostType>
void AddressBoth(Pair<HostType>& pair) {
	VHAL_CHECK_EQ(pair.a.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	VHAL_CHECK_EQ(pair.b.SetAddress(addressB, netmask24, noAddress), ResultStatus::ok);
}


// Sends one datagram from sa to sb, so that A holds B's MAC address and B holds A's. It is taken from B's queue, so afterwards a send of A to B
// goes out at once, and B's queue is empty.
template <typename HostType>
void Warm(Pair<HostType>& pair, UdpSocket sa, UdpSocket sb) {
	const std::array<uint8, 1> warm = { 0x77 };
	VHAL_CHECK_EQ(pair.a.SendTo(sa, Endpoint{ addressB, portB }, warm), ResultStatus::ok);
	Exchange(pair.a, pair.b);
	std::array<uint8, 16> buffer{};
	Result<UdpDatagram> taken = pair.b.ReceiveFrom(sb, buffer);
	VHAL_CHECK(taken.IsOk());
}


// The checksum field of a UDP datagram at offset 34 of the frame is at 40 and 41.
uint16 ChecksumOf(std::span<const uint8> frame) {
	return static_cast<uint16>((static_cast<uint16>(frame[40]) << 8U) | static_cast<uint16>(frame[41]));
}


}


// A datagram from A's port 5000 to B's port 9000 with the data "hello", sent after the first ARP exchange. The UDP datagram, in the IPv4 payload
// at frame offset 34, is:
//   source port 5000       13 88
//   destination port 9000  23 28
//   length 13              00 0D
//   checksum               01 F6  (worked below)
//   data "hello"           68 65 6C 6C 6F
// The checksum is the one's complement of the sum of the 16-bit words of the pseudo-header and the datagram (RFC 768, RFC 1071). The pseudo-header
// holds the source C0 A8 01 0A, the destination C0 A8 01 01, a zero byte, the protocol 11 (0x0011) and the length 0x000D. Its words sum to
// C0A8 + 010A + C0A8 + 0101 + 0011 + 000D = 0x18379. The datagram, with its checksum still zero, has the words 1388, 2328, 000D, 0000, 6865, 6C6C
// and 6F00 (the odd last byte padded with a zero byte), and they sum to 0x17A8E. The two sums are 0x2FE07, which folds to 0xFE09, and its
// complement is 0x01F6. The test checks the frame against these bytes, not against an encoder.
static void UdpDatagramIsSentByteExactAndDelivered() {
	simulatedNowMs = 0U;
	Pair<UdpInterfaceType> pair;
	AddressBoth(pair);
	UdpSocket sa = Opened(pair.a.OpenUdp(portA));
	UdpSocket sb = Opened(pair.b.OpenUdp(portB));

	VHAL_CHECK_EQ(pair.a.SendTo(sa, Endpoint{ addressB, portB }, helloData), ResultStatus::ok);
	VHAL_CHECK_EQ(pair.linkA.SentCount(), 2U);
	VHAL_CHECK_EQ(EtherTypeOf(pair.linkA.SentFrame(1)), 0x0806U);
	Exchange(pair.a, pair.b);

	VHAL_CHECK_EQ(pair.linkA.SentCount(), 3U);
	std::span<const uint8> frame = pair.linkA.SentFrame(2);
	VHAL_CHECK_EQ(EtherTypeOf(frame), 0x0800U);
	VHAL_CHECK(DestinationOf(frame) == macB);
	VHAL_CHECK_EQ(frame[23], 17U);
	const std::array<uint8, 13> expected = { 0x13, 0x88, 0x23, 0x28, 0x00, 0x0D, 0x01, 0xF6, 0x68, 0x65, 0x6C, 0x6C, 0x6F };
	VHAL_CHECK(SameBytes(frame.subspan(34U, 13U), expected));

	std::array<uint8, 16> buffer{};
	Result<UdpDatagram> taken = pair.b.ReceiveFrom(sb, buffer);
	VHAL_CHECK(taken.IsOk());
	VHAL_CHECK_EQ(taken.Value().size, 5U);
	VHAL_CHECK(!taken.Value().truncated);
	VHAL_CHECK(taken.Value().from == (Endpoint{ addressA, portA }));
	VHAL_CHECK(std::equal(helloData.begin(), helloData.end(), buffer.begin()));
	VHAL_CHECK_EQ(pair.b.ReceiveFrom(sb, buffer).Error(), ResultStatus::timeout);
}


// B answers A on the port A's datagram came from: the cache holds A from the ARP request, so the answer goes out at once, with no ARP.
static void AnswerGoesOutAtOnceFromTheCache() {
	simulatedNowMs = 0U;
	Pair<UdpInterfaceType> pair;
	AddressBoth(pair);
	UdpSocket sa = Opened(pair.a.OpenUdp(portA));
	UdpSocket sb = Opened(pair.b.OpenUdp(portB));
	Warm(pair, sa, sb);

	const std::array<uint8, 4> pong = { 0x70, 0x6F, 0x6E, 0x67 };
	std::size_t before = pair.linkB.SentCount();
	VHAL_CHECK_EQ(pair.b.SendTo(sb, Endpoint{ addressA, portA }, pong), ResultStatus::ok);
	VHAL_CHECK_EQ(pair.linkB.SentCount(), before + 1U);
	VHAL_CHECK_EQ(EtherTypeOf(pair.linkB.SentFrame(before)), 0x0800U);
	VHAL_CHECK(DestinationOf(pair.linkB.SentFrame(before)) == macA);

	Exchange(pair.a, pair.b);
	std::array<uint8, 16> buffer{};
	Result<UdpDatagram> taken = pair.a.ReceiveFrom(sa, buffer);
	VHAL_CHECK(taken.IsOk());
	VHAL_CHECK_EQ(taken.Value().size, 4U);
	VHAL_CHECK(taken.Value().from == (Endpoint{ addressB, portB }));
	VHAL_CHECK(std::equal(pong.begin(), pong.end(), buffer.begin()));
}


// Port 0 takes an ephemeral port in 49152 to 65535, and skips a port that an open socket holds. A port that is bound is refused. A closed
// socket's handle is stale: each call with it returns notExist, and a socket opened again on the same port has a new handle. The table of
// Udp(4) holds four open sockets, and a fifth is refused with busy.
static void PortsAreAllocatedRefusedAndStaleHandlesAreRefused() {
	simulatedNowMs = 0U;
	SimulatedLink link(macA);
	UdpInterfaceType host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);

	UdpSocket ephemeral = Opened(host.OpenUdp(0U));
	Result<uint16> ephemeralPort = host.LocalPortOf(ephemeral);
	VHAL_CHECK(ephemeralPort.IsOk());
	VHAL_CHECK(ephemeralPort.Value() >= 49152U);
	VHAL_CHECK(ephemeralPort.Value() <= 65535U);

	UdpSocket fixed = Opened(host.OpenUdp(portA));
	VHAL_CHECK_EQ(host.OpenUdp(portA).Error(), ResultStatus::addressAlreadyInUse);
	VHAL_CHECK_EQ(host.CloseUdp(fixed), ResultStatus::ok);
	VHAL_CHECK_EQ(host.SendTo(fixed, Endpoint{ addressB, portB }, helloData), ResultStatus::notExist);
	std::array<uint8, 8> buffer{};
	VHAL_CHECK_EQ(host.ReceiveFrom(fixed, buffer).Error(), ResultStatus::notExist);
	VHAL_CHECK_EQ(host.CloseUdp(fixed), ResultStatus::notExist);
	VHAL_CHECK_EQ(host.LocalPortOf(fixed).Error(), ResultStatus::notExist);

	UdpSocket reopened = Opened(host.OpenUdp(portA));
	VHAL_CHECK(reopened.generation != fixed.generation);
	VHAL_CHECK_EQ(host.SendTo(fixed, Endpoint{ addressB, portB }, helloData), ResultStatus::notExist);

	// Two more ephemeral sockets fill the table: the third port is not the first, since the search moves on. A fifth socket is refused with busy.
	UdpSocket third = Opened(host.OpenUdp(0U));
	Result<uint16> thirdPort = host.LocalPortOf(third);
	VHAL_CHECK(thirdPort.IsOk());
	VHAL_CHECK(thirdPort.Value() != ephemeralPort.Value());
	VHAL_CHECK(thirdPort.Value() >= 49152U);
	UdpSocket fourth = Opened(host.OpenUdp(0U));
	VHAL_CHECK(fourth.IsValid());
	VHAL_CHECK_EQ(host.OpenUdp(0U).Error(), ResultStatus::busy);
	VHAL_CHECK_EQ(host.OpenUdp(portB).Error(), ResultStatus::busy);

	// A datagram larger than the frame allows is refused: 1473 bytes of data make 1501 bytes of IPv4 datagram. 1472 bytes fit, and queue for ARP.
	std::array<uint8, 1473> tooLong{};
	VHAL_CHECK_EQ(host.SendTo(reopened, Endpoint{ addressB, portB }, tooLong), ResultStatus::messageTooLong);
	std::array<uint8, 1472> fits{};
	VHAL_CHECK_EQ(host.SendTo(reopened, Endpoint{ addressB, portB }, fits), ResultStatus::ok);
}


// A datagram longer than the buffer is copied up to the buffer's size and marked truncated. The rest is dropped, and the next datagram is whole.
static void ReceiveTruncatesIntoAShortBuffer() {
	simulatedNowMs = 0U;
	Pair<UdpInterfaceType> pair;
	AddressBoth(pair);
	UdpSocket sa = Opened(pair.a.OpenUdp(portA));
	UdpSocket sb = Opened(pair.b.OpenUdp(portB));
	Warm(pair, sa, sb);

	VHAL_CHECK_EQ(pair.a.SendTo(sa, Endpoint{ addressB, portB }, helloData), ResultStatus::ok);
	VHAL_CHECK_EQ(pair.a.SendTo(sa, Endpoint{ addressB, portB }, helloData), ResultStatus::ok);
	Exchange(pair.a, pair.b);

	std::array<uint8, 3> shortBuffer{};
	Result<UdpDatagram> cut = pair.b.ReceiveFrom(sb, shortBuffer);
	VHAL_CHECK(cut.IsOk());
	VHAL_CHECK_EQ(cut.Value().size, 3U);
	VHAL_CHECK(cut.Value().truncated);
	VHAL_CHECK(std::equal(shortBuffer.begin(), shortBuffer.end(), helloData.begin()));

	std::array<uint8, 8> roomy{};
	Result<UdpDatagram> whole = pair.b.ReceiveFrom(sb, roomy);
	VHAL_CHECK(whole.IsOk());
	VHAL_CHECK_EQ(whole.Value().size, 5U);
	VHAL_CHECK(!whole.Value().truncated);
	VHAL_CHECK_EQ(pair.b.ReceiveFrom(sb, roomy).Error(), ResultStatus::timeout);
}


// The queue of a socket is a byte budget of 40 bytes. Each "hello" takes 13 bytes, so three fit, and the fourth is dropped and counted. The
// three that fit are received in order, and the queue is then empty.
static void FullQueueDropsAndCounts() {
	simulatedNowMs = 0U;
	Pair<SmallQueueInterfaceType> pair;
	AddressBoth(pair);
	UdpSocket sa = Opened(pair.a.OpenUdp(portA));
	UdpSocket sb = Opened(pair.b.OpenUdp(portB));
	Warm(pair, sa, sb);

	for (int index = 0; index < 4; index++) {
		VHAL_CHECK_EQ(pair.a.SendTo(sa, Endpoint{ addressB, portB }, helloData), ResultStatus::ok);
	}

	Exchange(pair.a, pair.b);
	VHAL_CHECK_EQ(pair.b.GetUdpStatistics().datagramsReceived, 5U);
	VHAL_CHECK_EQ(pair.b.GetUdpStatistics().datagramsDroppedQueueFull, 1U);

	std::array<uint8, 8> buffer{};
	for (int index = 0; index < 3; index++) {
		Result<UdpDatagram> taken = pair.b.ReceiveFrom(sb, buffer);
		VHAL_CHECK(taken.IsOk());
	}

	VHAL_CHECK_EQ(pair.b.ReceiveFrom(sb, buffer).Error(), ResultStatus::timeout);
}


// A checksum that does not verify is dropped and counted. A checksum of zero means none was computed, and the datagram is accepted (RFC 768).
// The checksum that the sender computes as zero is sent as 0xFFFF, and a receiver takes it as a checksum that verifies.
static void BadChecksumIsDroppedAndZeroIsAccepted() {
	simulatedNowMs = 0U;
	SimulatedLink link(macB);
	UdpInterfaceType host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressB, netmask24, noAddress), ResultStatus::ok);
	UdpSocket sb = Opened(host.OpenUdp(portB));

	std::array<uint8, 64> frame{};
	std::size_t size = BuildUdpFrame(frame, macA, addressA, macB, addressB, portA, portB, helloData, false, 0U);
	uint16 correct = ChecksumOf(std::span<const uint8>(frame).first(size));
	uint16 wrong = static_cast<uint16>(correct ^ 0x0100U);
	VHAL_CHECK(wrong != 0U);
	size = BuildUdpFrame(frame, macA, addressA, macB, addressB, portA, portB, helloData, true, wrong);
	VHAL_CHECK_EQ(link.Inject(std::span<const uint8>(frame.data(), size)), ResultStatus::ok);
	host.Poll();
	VHAL_CHECK_EQ(host.GetUdpStatistics().datagramsBadChecksum, 1U);
	VHAL_CHECK_EQ(host.GetUdpStatistics().datagramsReceived, 1U);
	std::array<uint8, 8> buffer{};
	VHAL_CHECK_EQ(host.ReceiveFrom(sb, buffer).Error(), ResultStatus::timeout);

	size = BuildUdpFrame(frame, macA, addressA, macB, addressB, portA, portB, helloData, true, 0U);
	VHAL_CHECK_EQ(link.Inject(std::span<const uint8>(frame.data(), size)), ResultStatus::ok);
	host.Poll();
	Result<UdpDatagram> zero = host.ReceiveFrom(sb, buffer);
	VHAL_CHECK(zero.IsOk());
	VHAL_CHECK_EQ(zero.Value().size, 5U);

	const std::array<uint8, 2> crafted = { 0x45, 0xCE };
	size = BuildUdpFrame(frame, macA, addressA, macB, addressB, portA, portB, crafted, true, 0xFFFFU);
	VHAL_CHECK_EQ(link.Inject(std::span<const uint8>(frame.data(), size)), ResultStatus::ok);
	host.Poll();
	Result<UdpDatagram> sum = host.ReceiveFrom(sb, buffer);
	VHAL_CHECK(sum.IsOk());
	VHAL_CHECK_EQ(sum.Value().size, 2U);
	VHAL_CHECK_EQ(host.GetUdpStatistics().datagramsBadChecksum, 1U);
	VHAL_CHECK_EQ(link.SentCount(), 1U);
}


// A datagram whose computed checksum is zero goes out as 0xFFFF. The data 45 CE, after the ports, the length 000A and two zero words, makes the
// one's complement sum 0xFFFF, so the checksum comes out as zero. Worked by hand in the comment of the hello test, with the pseudo-header of A and
// B and the length 0x000A: the words of the sum are C0A8 + 010A + C0A8 + 0101 + 0011 + 000A + 1388 + 2328 + 000A + 0000 + 45CE, which fold to 0xFFFF.
static void ComputedZeroChecksumIsSentAsFfff() {
	simulatedNowMs = 0U;
	Pair<UdpInterfaceType> pair;
	AddressBoth(pair);
	UdpSocket sa = Opened(pair.a.OpenUdp(portA));
	UdpSocket sb = Opened(pair.b.OpenUdp(portB));
	Warm(pair, sa, sb);

	const std::array<uint8, 2> crafted = { 0x45, 0xCE };
	std::size_t before = pair.linkA.SentCount();
	VHAL_CHECK_EQ(pair.a.SendTo(sa, Endpoint{ addressB, portB }, crafted), ResultStatus::ok);
	std::span<const uint8> frame = pair.linkA.SentFrame(before);
	const std::array<uint8, 10> expected = { 0x13, 0x88, 0x23, 0x28, 0x00, 0x0A, 0xFF, 0xFF, 0x45, 0xCE };
	VHAL_CHECK(SameBytes(frame.subspan(34U, 10U), expected));

	Exchange(pair.a, pair.b);
	std::array<uint8, 8> buffer{};
	Result<UdpDatagram> taken = pair.b.ReceiveFrom(sb, buffer);
	VHAL_CHECK(taken.IsOk());
	VHAL_CHECK_EQ(taken.Value().size, 2U);
}


// A datagram to a port with no socket is answered with ICMP Destination Unreachable, Port Unreachable (RFC 792, RFC 1122 section 4.1.3.1). The
// answer is sent to the source MAC of the frame, at once, with no ARP. Its message is type 3 and code 3, four unused zero bytes, then the IP
// header of the datagram and the first 8 bytes of its data. The message's checksum verifies (IcmpPacket::Decode). The rate limit is 100 ms on
// the fake clock: a second answer within it is suppressed and counted, and one after it is sent.
static void PortUnreachableIsSentByteExactAndRateLimited() {
	simulatedNowMs = 0U;
	SimulatedLink link(macB);
	UdpInterfaceType host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressB, netmask24, noAddress), ResultStatus::ok);

	std::array<uint8, 64> frame{};
	std::size_t size = BuildUdpFrame(frame, macA, addressA, macB, addressB, portA, 7777U, helloData, false, 0U);
	VHAL_CHECK_EQ(link.Inject(std::span<const uint8>(frame.data(), size)), ResultStatus::ok);
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), 2U);

	std::span<const uint8> reply = link.SentFrame(1);
	VHAL_CHECK_EQ(EtherTypeOf(reply), 0x0800U);
	VHAL_CHECK(DestinationOf(reply) == macA);
	VHAL_CHECK_EQ(reply[23], 1U);
	VHAL_CHECK(std::equal(addressB.bytes, addressB.bytes + Ipv4Address::size, reply.begin() + 26));
	VHAL_CHECK(std::equal(addressA.bytes, addressA.bytes + Ipv4Address::size, reply.begin() + 30));
	std::span<const uint8> message = reply.subspan(34U);
	VHAL_CHECK_EQ(message[0], 3U);
	VHAL_CHECK_EQ(message[1], 3U);
	VHAL_CHECK(message[4] == 0U && message[5] == 0U && message[6] == 0U && message[7] == 0U);
	VHAL_CHECK(std::equal(message.begin() + 8, message.begin() + 36, frame.begin() + 14));
	Result<TcpIp::IcmpPacket> decoded = TcpIp::IcmpPacket::Decode(message);
	VHAL_CHECK(decoded.IsOk());
	VHAL_CHECK_EQ(decoded.Value().data.size(), 28U);

	// Within 100 ms of the answer: suppressed. At 99 ms still suppressed, and at 100 ms sent.
	VHAL_CHECK_EQ(link.Inject(std::span<const uint8>(frame.data(), size)), ResultStatus::ok);
	host.Poll();
	simulatedNowMs = 99U;
	VHAL_CHECK_EQ(link.Inject(std::span<const uint8>(frame.data(), size)), ResultStatus::ok);
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), 2U);
	VHAL_CHECK_EQ(host.GetUdpStatistics().portUnreachableSuppressed, 2U);
	simulatedNowMs = 100U;
	VHAL_CHECK_EQ(link.Inject(std::span<const uint8>(frame.data(), size)), ResultStatus::ok);
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), 3U);
	VHAL_CHECK_EQ(host.GetUdpStatistics().portUnreachableSent, 2U);
}


// No answer goes to a broadcast destination (RFC 1122 section 3.2.2): a datagram to the limited broadcast with the broadcast MAC address gets
// no answer, and no counter moves except the received one.
static void PortUnreachableIsNotSentForBroadcast() {
	simulatedNowMs = 200U;
	SimulatedLink link(macB);
	UdpInterfaceType host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressB, netmask24, noAddress), ResultStatus::ok);

	std::array<uint8, 64> frame{};
	std::size_t size = BuildUdpFrame(frame, macA, addressA, broadcastMac, limitedBroadcast, portA, 7778U, helloData, false, 0U);
	VHAL_CHECK_EQ(link.Inject(std::span<const uint8>(frame.data(), size)), ResultStatus::ok);
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), 1U);
	VHAL_CHECK_EQ(host.GetUdpStatistics().datagramsReceived, 1U);
	VHAL_CHECK_EQ(host.GetUdpStatistics().portUnreachableSent, 0U);
	VHAL_CHECK_EQ(host.GetUdpStatistics().portUnreachableSuppressed, 0U);
}


// A broadcast send needs a socket that allows it: without the flag it is refused with permissionDenied. With the flag it goes to the broadcast
// MAC address at once, with no ARP. B's socket on the port takes it, and the datagram is from A's socket.
static void BroadcastNeedsTheFlagAndGoesWithoutArp() {
	simulatedNowMs = 0U;
	Pair<UdpInterfaceType> pair;
	AddressBoth(pair);
	UdpSocket plain = Opened(pair.a.OpenUdp(portA));
	UdpSocket allowed = Opened(pair.a.OpenUdp(5001U, true));
	UdpSocket sb = Opened(pair.b.OpenUdp(portB));

	const std::array<uint8, 2> bc = { 0x62, 0x63 };
	VHAL_CHECK_EQ(pair.a.SendTo(plain, Endpoint{ limitedBroadcast, portB }, bc), ResultStatus::permissionDenied);
	std::size_t before = pair.linkA.SentCount();
	VHAL_CHECK_EQ(pair.a.SendTo(allowed, Endpoint{ limitedBroadcast, portB }, bc), ResultStatus::ok);
	VHAL_CHECK_EQ(pair.linkA.SentCount(), before + 1U);
	VHAL_CHECK(DestinationOf(pair.linkA.SentFrame(before)) == broadcastMac);
	VHAL_CHECK_EQ(EtherTypeOf(pair.linkA.SentFrame(before)), 0x0800U);

	Exchange(pair.a, pair.b);
	std::array<uint8, 8> buffer{};
	Result<UdpDatagram> taken = pair.b.ReceiveFrom(sb, buffer);
	VHAL_CHECK(taken.IsOk());
	VHAL_CHECK_EQ(taken.Value().size, 2U);
	VHAL_CHECK(taken.Value().from == (Endpoint{ addressA, 5001U }));
}


// A multicast group (RFC 1112 section 6.4): a datagram to a group goes to its mapped MAC address with no ARP, whether or not anyone has joined. It
// is received only once B has joined the group on the port. Without a join it is dropped and counted in multicastNotJoined. After a leave it is
// dropped again. A frame whose MAC is not the mapped address of its group is not for us.
static void MulticastNeedsAJoinAndTheMappedMac() {
	simulatedNowMs = 0U;
	Pair<MulticastInterfaceType> pair;
	AddressBoth(pair);
	UdpSocket sa = Opened(pair.a.OpenUdp(portA));
	UdpSocket sb = Opened(pair.b.OpenUdp(portB));
	const std::array<uint8, 2> mc = { 0x6D, 0x63 };

	VHAL_CHECK_EQ(pair.b.JoinMulticast(sb, addressB), ResultStatus::invalidParameter);
	std::size_t before = pair.linkA.SentCount();
	VHAL_CHECK_EQ(pair.a.SendTo(sa, Endpoint{ group, portB }, mc), ResultStatus::ok);
	VHAL_CHECK_EQ(pair.linkA.SentCount(), before + 1U);
	VHAL_CHECK(DestinationOf(pair.linkA.SentFrame(before)) == groupMac);
	VHAL_CHECK_EQ(EtherTypeOf(pair.linkA.SentFrame(before)), 0x0800U);

	Exchange(pair.a, pair.b);
	VHAL_CHECK_EQ(pair.b.GetUdpStatistics().multicastNotJoined, 1U);
	std::array<uint8, 8> buffer{};
	VHAL_CHECK_EQ(pair.b.ReceiveFrom(sb, buffer).Error(), ResultStatus::timeout);

	VHAL_CHECK_EQ(pair.b.JoinMulticast(sb, group), ResultStatus::ok);
	VHAL_CHECK_EQ(pair.b.JoinMulticast(sb, group), ResultStatus::ok);
	VHAL_CHECK_EQ(pair.a.SendTo(sa, Endpoint{ group, portB }, mc), ResultStatus::ok);
	Exchange(pair.a, pair.b);
	Result<UdpDatagram> taken = pair.b.ReceiveFrom(sb, buffer);
	VHAL_CHECK(taken.IsOk());
	VHAL_CHECK_EQ(taken.Value().size, 2U);
	VHAL_CHECK(taken.Value().from == (Endpoint{ addressA, portA }));

	// A frame to the group's address with another group's MAC address: refused as not for us, with no count of the group.
	std::array<uint8, 64> frame{};
	const MacAddress otherMac{ { 0x01, 0x00, 0x5E, 0x00, 0x00, 0x01 } };
	std::size_t size = BuildUdpFrame(frame, macA, addressA, otherMac, group, portA, portB, mc, false, 0U);
	VHAL_CHECK_EQ(pair.linkB.Inject(std::span<const uint8>(frame.data(), size)), ResultStatus::ok);
	pair.b.Poll();
	VHAL_CHECK_EQ(pair.b.GetStatistics().framesNotForUs, 1U);
	VHAL_CHECK_EQ(pair.b.ReceiveFrom(sb, buffer).Error(), ResultStatus::timeout);

	VHAL_CHECK_EQ(pair.b.LeaveMulticast(sb, group), ResultStatus::ok);
	VHAL_CHECK_EQ(pair.b.LeaveMulticast(sb, group), ResultStatus::notFound);
	VHAL_CHECK_EQ(pair.a.SendTo(sa, Endpoint{ group, portB }, mc), ResultStatus::ok);
	Exchange(pair.a, pair.b);
	VHAL_CHECK_EQ(pair.b.GetUdpStatistics().multicastNotJoined, 2U);
	VHAL_CHECK_EQ(pair.b.ReceiveFrom(sb, buffer).Error(), ResultStatus::timeout);
}


// A multicast datagram to a port with no socket is dropped and counted as not joined, and it gets no Port Unreachable, as RFC 1122 section 3.2.2
// requires for a multicast destination.
static void MulticastToAClosedPortIsNotAnswered() {
	simulatedNowMs = 0U;
	SimulatedLink link(macB);
	MulticastInterfaceType host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressB, netmask24, noAddress), ResultStatus::ok);

	std::array<uint8, 64> frame{};
	std::size_t size = BuildUdpFrame(frame, macA, addressA, groupMac, group, portA, 7777U, helloData, false, 0U);
	VHAL_CHECK_EQ(link.Inject(std::span<const uint8>(frame.data(), size)), ResultStatus::ok);
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), 1U);
	VHAL_CHECK_EQ(host.GetUdpStatistics().multicastNotJoined, 1U);
	VHAL_CHECK_EQ(host.GetUdpStatistics().portUnreachableSent, 0U);
}


// Without Udp() a UDP datagram is counted as unsupported, as in stage 1b-1: it is not answered, and the interface keeps no UDP state.
static void UdpIsUnsupportedWithoutUdp() {
	simulatedNowMs = 0U;
	SimulatedLink link(macB);
	NoUdpInterfaceType host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressB, netmask24, noAddress), ResultStatus::ok);

	std::array<uint8, 64> frame{};
	std::size_t size = BuildUdpFrame(frame, macA, addressA, macB, addressB, portA, portB, helloData, false, 0U);
	VHAL_CHECK_EQ(link.Inject(std::span<const uint8>(frame.data(), size)), ResultStatus::ok);
	host.Poll();
	VHAL_CHECK_EQ(host.GetStatistics().framesUnsupported, 1U);
	VHAL_CHECK_EQ(link.SentCount(), 1U);
}


int main() {
	UdpDatagramIsSentByteExactAndDelivered();
	AnswerGoesOutAtOnceFromTheCache();
	PortsAreAllocatedRefusedAndStaleHandlesAreRefused();
	ReceiveTruncatesIntoAShortBuffer();
	FullQueueDropsAndCounts();
	BadChecksumIsDroppedAndZeroIsAccepted();
	ComputedZeroChecksumIsSentAsFfff();
	PortUnreachableIsSentByteExactAndRateLimited();
	PortUnreachableIsNotSentForBroadcast();
	BroadcastNeedsTheFlagAndGoesWithoutArp();
	MulticastNeedsAJoinAndTheMappedMac();
	MulticastToAClosedPortIsNotAnswered();
	UdpIsUnsupportedWithoutUdp();
	return VhalCheck::Finish("TestUdpSocket");
}
