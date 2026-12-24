#include "TcpInterfaceTestSupport.h"
#include <Protocols/Network/EthernetLink.h>
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InternetChecksum.h>
#include <Protocols/Network/TcpIp/Ipv4Packet.h>
#include <Protocols/Network/TcpIp/TcpSocket.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <array>
#include <cstddef>
#include <span>


// The TCP frames of the interface, as they arrive and as they leave: a frame cut at any length, a SYN with IPv4 options and Ethernet padding,
// and the size of the segments that we send for each MSS option of the peer. The frames of the peer are built by hand, so the checks do not
// take their values from the codecs under test.
using namespace InterfaceTest;


// The data length of a TCP segment that the link took: the IPv4 total length less the IPv4 and the TCP headers.
static uint32 DataLengthOf(const SimulatedLink& link, std::size_t index) {
	std::span<const uint8> frame = link.SentFrame(index);
	std::size_t total = ReadBe16(frame, 16U);
	std::size_t headerLength = static_cast<std::size_t>(frame[46] >> 4U) * 4U;
	return static_cast<uint32>(total - 20U - headerLength);
}


// A segment of the peer that has no connection, delivered and polled. The frame is the one of the caller.
static void Receive(TcpInterfaceStatistics& host, SimulatedLink& link, const TestFrame& frame) {
	static_cast<void>(Deliver(link, frame));
	host.Poll();
}


// The frame of a segment that has no connection is 60 bytes with its Ethernet padding: 14 bytes of Ethernet, 20 of IPv4 and 20 of TCP. A cut of
// it below 54 bytes has no complete datagram, so it is refused as malformed, and a cut from 54 to 60 bytes is a complete datagram for a
// segment with no connection, which draws one reset each.
static void FramesCutAtEveryLengthDrawResetsOnlyWhenComplete() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceStatistics host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	TcpIp::TcpSegment segment = MakeSegment(80U, 9999U, 5000U, 0U, tcpSyn, 1024U);
	TestFrame frame = PeerSegment(macB, macA, addressB, addressA, segment, 7U);
	VHAL_CHECK_EQ(frame.length, 60U);
	for (std::size_t length = 1U; length <= frame.length; length++) {
		VHAL_CHECK(Deliver(link, TestFrame{ frame.bytes, length }));
		host.Poll();
	}

	TcpIp::TcpStatistics statistics = host.GetTcpStatistics();
	VHAL_CHECK_EQ(statistics.resetsSent, 7U);
	VHAL_CHECK_EQ(statistics.segmentsReceived, 7U);
}


// A SYN in a frame of IPv4 with four bytes of options (IHL 6) and Ethernet padding to 60 bytes: the datagram is read past its options, and the
// SYN gets its reset with the acknowledgment of its sequence number plus one (RFC 9293 section 3.10.7.1). The checksums are worked by hand here.
static void SynWithIpv4OptionsAndPadding() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceStatistics host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	std::array<uint8, 60> frame{};
	for (std::size_t index = 0U; index < 6U; index++) {
		frame[index] = macA.bytes[index];
		frame[6U + index] = macB.bytes[index];
	}
	frame[12] = 0x08U;
	frame[13] = 0x00U;
	frame[14] = 0x46U;
	frame[16] = 0x00U;
	frame[17] = 44U;
	frame[18] = 0x00U;
	frame[19] = 0x01U;
	frame[20] = 0x40U;
	frame[22] = 64U;
	frame[23] = 6U;
	for (std::size_t index = 0U; index < 4U; index++) {
		frame[26U + index] = addressB.bytes[index];
		frame[30U + index] = addressA.bytes[index];
	}
	frame[34] = 0x01U;
	frame[35] = 0x01U;
	frame[36] = 0x01U;
	frame[37] = 0x01U;
	frame[38] = 0x00U;
	frame[39] = 80U;
	frame[40] = 0x15U;
	frame[41] = 0xB3U;
	frame[42] = 0x00U;
	frame[43] = 0x00U;
	frame[44] = 0x03U;
	frame[45] = 0xE8U;
	frame[50] = 0x50U;
	frame[51] = tcpSyn;
	frame[52] = 0x00U;
	frame[53] = 100U;
	frame[58] = 0xAAU;
	frame[59] = 0xAAU;
	TcpIp::InternetChecksum ipSum;
	ipSum.Add(std::span<const uint8>(frame.data() + 14U, 24U));
	uint16 ipCheck = ipSum.Finish();
	frame[24] = static_cast<uint8>(ipCheck >> 8U);
	frame[25] = static_cast<uint8>(ipCheck & 0xFFU);
	TcpIp::InternetChecksum tcpSum;
	TcpIp::Ipv4Packet::AddPseudoHeader(tcpSum, addressB, addressA, TcpIp::Ipv4Packet::protocolTcp, 20U);
	tcpSum.Add(std::span<const uint8>(frame.data() + 38U, 20U));
	uint16 tcpCheck = tcpSum.Finish();
	frame[54] = static_cast<uint8>(tcpCheck >> 8U);
	frame[55] = static_cast<uint8>(tcpCheck & 0xFFU);
	TestFrame test;
	test.bytes = std::array<uint8, EthernetLink::MaxFrameSize>{};
	for (std::size_t index = 0U; index < frame.size(); index++) {
		test.bytes[index] = frame[index];
	}
	test.length = frame.size();

	std::size_t before = link.SentCount();
	Receive(host, link, test);
	VHAL_CHECK_EQ(link.SentCount(), before + 1U);
	VHAL_CHECK_EQ(SentFlags(link, before), static_cast<uint8>(tcpRst | tcpAck));
	VHAL_CHECK_EQ(SentAcknowledgment(link, before), 1001U);
	VHAL_CHECK_EQ(SentDestinationPort(link, before), peerPort);
}


// The data of our segments for each MSS option of the peer: 0 (absent, so 536), 1 (a floor of 64, our departure from RFC 9293 section 3.7.1),
// 536, 1460 and 9000 (taken as 1460, the send limit of a 1500-byte link: its MTU less 40). Our SYN announces 1460, and 2048 bytes are sent
// through the default ring of 2048 bytes, whose half, 1024, is the largest segment we send (see TcpSegmentSizes). So the rows of 1460 and 9000
// send 1024 bytes.
static void SegmentSizesForEachPeerMss() {
	const std::array<uint16, 5U> peerMss{ 0U, 1U, 536U, 1460U, 9000U };
	const std::array<uint32, 5U> expected{ 536U, 64U, 536U, 1024U, 1024U };
	std::array<uint8, 2048U> payload{};
	for (std::size_t row = 0U; row < peerMss.size(); row++) {
		simulatedNowMs = 1000U;
		SimulatedLink link(macA);
		TcpInterfaceOne host(link);
		VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
		uint16 localPort = 0U;
		uint32 localSequence = 0U;
		std::size_t before = link.SentCount();
		TcpIp::TcpSocket socket = OpenScripted(host, link, Endpoint{ addressB, peerPort }, macB, 20480U, 65535U, peerMss[row], TcpIp::TcpSocketSettings{}, localPort, localSequence);
		VHAL_CHECK(socket.IsValid());
		std::size_t syn = before + 1U;
		VHAL_CHECK_EQ(SentFlags(link, syn), tcpSyn);
		VHAL_CHECK_EQ(static_cast<uint32>(ReadBe16(link.SentFrame(syn), 56U)), 1460U);
		std::size_t afterHandshake = link.SentCount();
		VHAL_CHECK_EQ(host.SendTcp(socket, payload).Value(), 2048U);
		uint32 largest = 0U;
		for (std::size_t index = afterHandshake; index < link.SentCount(); index++) {
			if (SentIsTcp(link, index) && DataLengthOf(link, index) > largest) {
				largest = DataLengthOf(link, index);
			}
		}
		VHAL_CHECK_EQ(largest, expected[row]);
	}
}


// The builders of the size tests: the smallest transmit buffer that Tcp() takes, and a receive ring of 536 bytes.
static constexpr auto BuildSmallTransmitBuffer() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp().TransmitBufferSize(590U);
}


static constexpr auto BuildSmallReceiveRing() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(1U, 2048U, 536U);
}


using TcpSmallTransmitBufferInterface = TcpIp::Interface<&BuildSmallTransmitBuffer>;
using TcpSmallReceiveRingInterface = TcpIp::Interface<&BuildSmallReceiveRing>;


// A transmit buffer of 590 bytes holds 54 bytes of headers and 536 bytes of data, so a segment we send is at most 536 bytes, although the link
// (1500 bytes) and the peer's MSS (1460) allow more. 2048 bytes are sent to a peer that announces 1460, and the largest data length is 536.
static void TransmitBufferOf590GivesSegmentsOf536() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpSmallTransmitBufferInterface host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	uint16 localPort = 0U;
	uint32 localSequence = 0U;
	TcpIp::TcpSocket socket = OpenScripted(host, link, Endpoint{ addressB, peerPort }, macB, 20480U, 65535U, 1460U, TcpIp::TcpSocketSettings{}, localPort, localSequence);
	VHAL_CHECK(socket.IsValid());
	std::size_t afterHandshake = link.SentCount();
	std::array<uint8, 2048U> payload{};
	VHAL_CHECK_EQ(host.SendTcp(socket, payload).Value(), 2048U);
	uint32 largest = 0U;
	for (std::size_t index = afterHandshake; index < link.SentCount(); index++) {
		if (SentIsTcp(link, index) && DataLengthOf(link, index) > largest) {
			largest = DataLengthOf(link, index);
		}
	}

	VHAL_CHECK_EQ(largest, 536U);
}


// The announced segment size is the smaller of the link's MTU less 40 and the receive ring: a ring of 536 bytes announces 536 in the SYN's MSS
// option, and the default ring of 2048 bytes announces 1460, the link's MTU less 40.
static void AnnouncedSizeIsTheSmallerOfTheLinkAndTheReceiveRing() {
	simulatedNowMs = 1000U;
	SimulatedLink smallLink(macA);
	TcpSmallReceiveRingInterface smallHost(smallLink);
	VHAL_CHECK_EQ(smallHost.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	uint16 localPort = 0U;
	uint32 localSequence = 0U;
	std::size_t smallBefore = smallLink.SentCount();
	VHAL_CHECK(OpenScripted(smallHost, smallLink, Endpoint{ addressB, peerPort }, macB, 20480U, 65535U, 0U, TcpIp::TcpSocketSettings{}, localPort, localSequence).IsValid());
	VHAL_CHECK_EQ(static_cast<uint32>(ReadBe16(smallLink.SentFrame(smallBefore + 1U), 56U)), 536U);

	SimulatedLink link(macA);
	TcpInterfaceOne host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	std::size_t before = link.SentCount();
	VHAL_CHECK(OpenScripted(host, link, Endpoint{ addressB, peerPort }, macB, 20480U, 65535U, 0U, TcpIp::TcpSocketSettings{}, localPort, localSequence).IsValid());
	VHAL_CHECK_EQ(static_cast<uint32>(ReadBe16(link.SentFrame(before + 1U), 56U)), 1460U);
}


// The builders of the send-ring test: rings of 536, 2919, 2920 and 4096 bytes. The ring of 2048 bytes is TcpInterfaceOne.
static constexpr auto BuildRing536() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(1U, 536U, 536U);
}


static constexpr auto BuildRing2919() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(1U, 2919U, 2919U);
}


static constexpr auto BuildRing2920() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(1U, 2920U, 2920U);
}


static constexpr auto BuildRing4096() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(1U, 4096U, 4096U);
}


using TcpRing536Interface = TcpIp::Interface<&BuildRing536>;
using TcpRing2919Interface = TcpIp::Interface<&BuildRing2919>;
using TcpRing2920Interface = TcpIp::Interface<&BuildRing2920>;
using TcpRing4096Interface = TcpIp::Interface<&BuildRing4096>;


// The largest data length of our segments, for a send ring of the host's size and a peer that announces 1460 (so the peer's MSS is not the
// limit). The payload is 4096 bytes; a ring takes what fits, and the largest segment is the one that the ring allows (RFC 9293 section 3.7.1).
template <typename HostType>
static void ExpectLargestSegmentOfTheRing(uint32 expected) {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	HostType host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	uint16 localPort = 0U;
	uint32 localSequence = 0U;
	TcpIp::TcpSocket socket = OpenScripted(host, link, Endpoint{ addressB, peerPort }, macB, 20480U, 65535U, 1460U, TcpIp::TcpSocketSettings{}, localPort, localSequence);
	VHAL_CHECK(socket.IsValid());
	std::size_t afterHandshake = link.SentCount();
	std::array<uint8, 4096U> payload{};
	VHAL_CHECK(host.SendTcp(socket, payload).IsOk());
	uint32 largest = 0U;
	for (std::size_t index = afterHandshake; index < link.SentCount(); index++) {
		if (SentIsTcp(link, index) && DataLengthOf(link, index) > largest) {
			largest = DataLengthOf(link, index);
		}
	}

	VHAL_CHECK_EQ(largest, expected);
}


// RFC 9293 section 3.7.1 and our rule (TcpSegmentSizes): a segment is at most half the send ring, so two full segments fit into it, and at
// most the link's MTU less 40. Rings of 536 give 268, of 2048 give 1024, of 2919 give 1459, of 2920 give 1460 (the link's limit), and 4096
// gives 1460.
static void LargestSegmentIsHalfTheSendRing() {
	ExpectLargestSegmentOfTheRing<TcpRing536Interface>(268U);
	ExpectLargestSegmentOfTheRing<TcpInterfaceOne>(1024U);
	ExpectLargestSegmentOfTheRing<TcpRing2919Interface>(1459U);
	ExpectLargestSegmentOfTheRing<TcpRing2920Interface>(1460U);
	ExpectLargestSegmentOfTheRing<TcpRing4096Interface>(1460U);
}


// The broadcast MAC address, the destination of a frame that every host takes (IEEE 802.3).
static constexpr MacAddress broadcastFrameMac{ { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF } };


// A segment to a closed port, in a frame to the broadcast MAC address or to a group MAC address, gets no answer: RFC 9293 MUST-57 leaves a broadcast
// or multicast segment unanswered. Each frame is counted in framesNotForUs.
static void BroadcastAndMulticastSegmentsGetNoAnswer() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceStatistics host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	TcpIp::TcpSegment segment = MakeSegment(80U, 9999U, 5000U, 0U, tcpSyn, 1024U);
	std::size_t before = link.SentCount();
	Receive(host, link, PeerSegment(macB, broadcastFrameMac, addressB, addressA, segment, 1U));
	Receive(host, link, PeerSegment(macB, groupMac, addressB, addressA, segment, 2U));
	VHAL_CHECK_EQ(link.SentCount(), before);
	VHAL_CHECK_EQ(host.GetStatistics().framesNotForUs, 2U);
	VHAL_CHECK_EQ(host.GetTcpStatistics().resetsSent, 0U);
}


// Two segments to a closed port in one Poll get two resets: a reset is not rate-limited, since RFC 9293 section 3.10.7.1 names no limit for the
// reset of a segment that has no connection. The acknowledgment of each is its sequence number plus one, as the SYN takes one.
static void TwoSegmentsToAClosedPortGetTwoResets() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceStatistics host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	TcpIp::TcpSegment first = MakeSegment(80U, 9999U, 5000U, 0U, tcpSyn, 1024U);
	TcpIp::TcpSegment second = MakeSegment(80U, 9999U, 6000U, 0U, tcpSyn, 1024U);
	std::size_t before = link.SentCount();
	VHAL_CHECK(Deliver(link, PeerSegment(macB, macA, addressB, addressA, first, 1U)));
	VHAL_CHECK(Deliver(link, PeerSegment(macB, macA, addressB, addressA, second, 2U)));
	host.Poll();
	VHAL_CHECK_EQ(host.GetTcpStatistics().resetsSent, 2U);
	VHAL_CHECK_EQ(link.SentCount(), before + 2U);
	VHAL_CHECK_EQ(SentAcknowledgment(link, before), 5001U);
	VHAL_CHECK_EQ(SentAcknowledgment(link, before + 1U), 6001U);
}


int main() {
	FramesCutAtEveryLengthDrawResetsOnlyWhenComplete();
	SynWithIpv4OptionsAndPadding();
	SegmentSizesForEachPeerMss();
	TransmitBufferOf590GivesSegmentsOf536();
	AnnouncedSizeIsTheSmallerOfTheLinkAndTheReceiveRing();
	LargestSegmentIsHalfTheSendRing();
	BroadcastAndMulticastSegmentsGetNoAnswer();
	TwoSegmentsToAClosedPortGetTwoResets();
	return VhalCheck::Finish("TestInterfaceTcpFrames");
}
