#include "TcpInterfaceTestSupport.h"
#include <Protocols/Network/TcpIp/Interface.h>
#include <algorithm>
#include <Protocols/Network/TcpIp/TcpSocket.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <array>
#include <cstddef>
#include <cstdio>
#include <span>


// The life of one active connection, from the frames of the interface. A scripted peer answers the ARP request and the SYN, sends its
// data and its FIN, and every frame that the interface sends is compared with the bytes that gen_vectors.py worked out from the RFCs. The
// clock starts at 1000 ms, so the initial sequence number is 1000 * 250 ticks plus the keyed hash of the four-tuple.
using namespace InterfaceTest;


// The peer's data, in order: its first data byte is peerSequence + 1 after its SYN.
inline constexpr std::array<uint8, 5> worldBytes = { 'w', 'o', 'r', 'l', 'd' };
inline constexpr std::array<uint8, 5> helloBytes = { 'h', 'e', 'l', 'l', 'o' };
inline constexpr uint32 peerSequence = 20480U;
inline constexpr MacAddress broadcastMacTest{ { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF } };
inline constexpr Ipv4Address limitedBroadcastTest(255, 255, 255, 255);


// RFC 9293 section 3.2 to 3.4 and figure 5: SYN, data both ways, the delayed ACK of RFC 9293 section 3.8.6.3, the FIN, and TIME-WAIT of 2 MSL.
static void LifeOfAConnectionByteForByte() {
	simulatedNowMs = 1000U;
	tcpRandomCalls = 0U;
	SimulatedLink link(macA);
	TcpInterfaceOneWithoutTimeWait host(link);
	VHAL_CHECK_EQ(tcpRandomCalls, 0U);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	ExpectSent("gratuitous ARP", link, 0U, TcpInterfaceVectors::gratuitousArp);

	TcpIp::TcpSocketSettings settings;
	Result<TcpIp::TcpSocket> opened = host.ConnectTcp(Endpoint{ addressB, peerPort }, settings);
	VHAL_CHECK(opened.IsOk());
	VHAL_CHECK(tcpRandomCalls > 0U);
	TcpIp::TcpSocket socket = opened.Value();
	ExpectSent("ARP request for the peer", link, 1U, TcpInterfaceVectors::arpRequestForB);
	VHAL_CHECK_EQ(link.SentCount(), 2U);

	// The data is queued before the handshake ends (RFC 9293 section 3.10.2): it goes out after the SYN,ACK.
	Result<uint32> queued = host.SendTcp(socket, helloBytes);
	VHAL_CHECK(queued.IsOk());
	VHAL_CHECK_EQ(queued.Value(), 5U);
	VHAL_CHECK_EQ(link.SentCount(), 2U);

	// The ARP reply makes the SYN go, once, with its MSS option (RFC 9293 section 3.7.1).
	VHAL_CHECK(link.Inject(ArpReplyFrame(macB, addressB, macA, addressA)) == ResultStatus::ok);
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), 3U);
	ExpectSent("SYN with the MSS option", link, 2U, TcpInterfaceVectors::lifeSyn);
	VHAL_CHECK_EQ(TcpInterfaceVectors::lifeLocalPort, SentSourcePort(link, 2U));

	// The SYN,ACK (RFC 9293 section 3.10.7.3): the connection is established, and the queued data goes out with the ACK in the same segment.
	TcpIp::TcpSegment synAck = MakeSegment(peerPort, TcpInterfaceVectors::lifeLocalPort, peerSequence, TcpInterfaceVectors::lifeInitialSequence + 1U,
		static_cast<uint8>(tcpSyn | tcpAck), 4096U);
	synAck.maximumSegmentSize = 1000U;
	VHAL_CHECK(Deliver(link, PeerSegment(macB, macA, addressB, addressA, synAck, 0x0300U)));
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), 4U);
	ExpectSent("data with the ACK and PSH", link, 3U, TcpInterfaceVectors::lifeHello);

	// The peer takes the data: no answer is owed, since the ACK was carried by the data.
	TcpIp::TcpSegment ackHello = MakeSegment(peerPort, TcpInterfaceVectors::lifeLocalPort, peerSequence + 1U, TcpInterfaceVectors::lifeInitialSequence + 6U,
		tcpAck, 4096U);
	VHAL_CHECK(Deliver(link, PeerSegment(macB, macA, addressB, addressA, ackHello, 0x0301U)));
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), 4U);

	// The peer's data arrives. The ACK is delayed by 200 ms (RFC 9293 section 3.8.6.3), and it is not sent before.
	TcpIp::TcpSegment world = MakeSegment(peerPort, TcpInterfaceVectors::lifeLocalPort, peerSequence + 1U, TcpInterfaceVectors::lifeInitialSequence + 6U,
		static_cast<uint8>(tcpPsh | tcpAck), 4096U);
	world.data = worldBytes;
	VHAL_CHECK(Deliver(link, PeerSegment(macB, macA, addressB, addressA, world, 0x0302U)));
	host.Poll();
	simulatedNowMs = 1199U;
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), 4U);
	simulatedNowMs = 1200U;
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), 5U);
	ExpectSent("ACK of the peer's data with the window of 2043", link, 4U, TcpInterfaceVectors::lifeAckWorld);

	// The application reads the five bytes. The window grew by 5, below half the ring, so no window update goes out (RFC 9293 section 3.8.6.2.2).
	std::array<uint8, 16> buffer{};
	Result<uint32> received = host.ReceiveTcp(socket, buffer);
	VHAL_CHECK(received.IsOk());
	VHAL_CHECK_EQ(received.Value(), 5U);
	VHAL_CHECK(buffer[0] == 'w' && buffer[4] == 'd');
	VHAL_CHECK_EQ(link.SentCount(), 5U);

	// CloseTcp sends our FIN at once (RFC 9293 section 3.6.1). The handle is released, so it is stale from now on.
	VHAL_CHECK_EQ(host.CloseTcp(socket), ResultStatus::ok);
	VHAL_CHECK_EQ(link.SentCount(), 6U);
	ExpectSent("FIN with the ACK", link, 5U, TcpInterfaceVectors::lifeFin);

	// The peer's ACK of our FIN and its own FIN (RFC 9293 section 3.10.7.4): we go to TIME-WAIT and answer the FIN at once.
	TcpIp::TcpSegment finFromPeer = MakeSegment(peerPort, TcpInterfaceVectors::lifeLocalPort, peerSequence + 1U + 5U, TcpInterfaceVectors::lifeInitialSequence + 7U,
		static_cast<uint8>(tcpFin | tcpAck), 4096U);
	VHAL_CHECK(Deliver(link, PeerSegment(macB, macA, addressB, addressA, finFromPeer, 0x0303U)));
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), 7U);
	ExpectSent("ACK of the peer's FIN", link, 6U, TcpInterfaceVectors::lifeFinAck);
	Result<TcpIp::TcpStatus> stale = host.StatusOf(socket);
	VHAL_CHECK(stale.IsErr());
	VHAL_CHECK_EQ(stale.Error(), ResultStatus::notExist);

	// TIME-WAIT lasts 2 MSL, 60 seconds from 1200 ms, when the peer's FIN came, and the slot is busy until then: a new connection is refused before that, and accepted after.
	simulatedNowMs = 1200U + 60000U - 1U;
	host.Poll();
	Result<TcpIp::TcpSocket> early = host.ConnectTcp(Endpoint{ addressB, peerPort }, settings);
	VHAL_CHECK(early.IsErr());
	VHAL_CHECK_EQ(early.Error(), ResultStatus::busy);
	simulatedNowMs = 1200U + 60000U;
	host.Poll();
	Result<TcpIp::TcpSocket> later = host.ConnectTcp(Endpoint{ addressB, peerPort }, settings);
	VHAL_CHECK(later.IsOk());
}


// RFC 9293 section 3.10.7.1: a segment that finds no connection gets a RST, which is sent to the frame's source MAC address, with no ARP.
static void ClosedPortAnswersWithReset() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceOne host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	VHAL_CHECK(link.Inject(TcpInterfaceVectors::peerSynToClosedPort) == ResultStatus::ok);
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), 2U);
	ExpectSent("RST for the closed port", link, 1U, TcpInterfaceVectors::rstForClosedPort);
}


// RFC 9293 MUST-57 and RFC 1122 section 4.2.3.10: a segment to a broadcast address, or in a frame to a broadcast or multicast MAC address, is
// dropped in silence. A segment from a group MAC address gets no reset, since no reply may go to a group.
static void NoResetForBroadcastOrGroup() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceOne host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);

	TcpIp::TcpSegment syn = MakeSegment(1234U, 9U, 7000U, 0U, tcpSyn, 1000U);
	VHAL_CHECK(Deliver(link, PeerSegment(macB, macA, addressB, limitedBroadcastTest, syn, 0x0400U)) == true);
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), 1U);

	VHAL_CHECK(Deliver(link, PeerSegment(macB, broadcastMacTest, addressB, addressA, syn, 0x0401U)));
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), 1U);

	VHAL_CHECK(Deliver(link, PeerSegment(groupMac, macA, addressB, addressA, syn, 0x0402U)));
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), 1U);
}


// The UDP module keeps sending while a TCP connection waits for the ARP reply of the same next hop (RFC 826): with ArpPending(2) the
// connection's SYN takes one pending place, the datagram takes the other, and both go out when the reply comes, the SYN first.
static void UdpSendsWhileTcpWaits() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceWithUdp host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);

	TcpIp::TcpSocketSettings settings;
	Result<TcpIp::TcpSocket> connection = host.ConnectTcp(Endpoint{ addressB, peerPort }, settings);
	VHAL_CHECK(connection.IsOk());
	VHAL_CHECK_EQ(link.SentCount(), 2U);

	Result<TcpIp::UdpSocket> socket = host.OpenUdp(0U);
	VHAL_CHECK(socket.IsOk());
	const std::array<uint8, 1> datagram = { 'u' };
	VHAL_CHECK_EQ(host.SendTo(socket.Value(), Endpoint{ addressB, 7000U }, datagram), ResultStatus::ok);
	VHAL_CHECK_EQ(link.SentCount(), 2U);

	VHAL_CHECK(link.Inject(ArpReplyFrame(macB, addressB, macA, addressA)) == ResultStatus::ok);
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), 4U);
	VHAL_CHECK_EQ(SentProtocol(link, 2U), 6U);
	VHAL_CHECK_EQ(SentProtocol(link, 3U), 17U);
	VHAL_CHECK(link.SentFrame(3U)[42] == 'u');
}


// Without Tcp() the interface has none of the TCP functions, and a TCP segment is counted as an unsupported frame and not answered (RFC 9293
// section 3.10.7.1 applies only to an interface that speaks TCP).
template <typename HostType>
concept HasConnectTcp = requires(HostType& host) {
	host.ConnectTcp(Endpoint{}, TcpIp::TcpSocketSettings{});
};


static_assert(HasConnectTcp<TcpInterfaceOne>, "TcpIp: an interface with Tcp() has ConnectTcp");
static_assert(!HasConnectTcp<NoTcpInterfaceStatistics>, "TcpIp: an interface without Tcp() has no ConnectTcp");


static void WithoutTcpASegmentIsUnsupported() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	NoTcpInterfaceStatistics host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	VHAL_CHECK(link.Inject(TcpInterfaceVectors::peerSynToClosedPort) == ResultStatus::ok);
	host.Poll();
	VHAL_CHECK_EQ(host.GetStatistics().framesUnsupported, 1U);
	VHAL_CHECK_EQ(link.SentCount(), 1U);
}


// The window of the SYN,ACK is the peer's send window (RFC 9293 section 3.10.7.3 sets SND.WND from SEG.WND): the first send after the handshake
// carries no more than the 100 bytes that the peer offered, even though 300 are queued.
static void SynAckWindowLimitsTheFirstSend() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceOneWithoutTimeWait host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	Result<TcpIp::TcpSocket> opened = host.ConnectTcp(Endpoint{ addressB, peerPort }, TcpIp::TcpSocketSettings{});
	VHAL_CHECK(opened.IsOk());
	TcpIp::TcpSocket socket = opened.Value();
	VHAL_CHECK(link.Inject(ArpReplyFrame(macB, addressB, macA, addressA)) == ResultStatus::ok);
	host.Poll();
	std::size_t syn = LastSentTcpIndex(link);
	uint16 localPort = SentSourcePort(link, syn);
	uint32 initialSequence = SentSequence(link, syn);

	TcpIp::TcpSegment synAck = MakeSegment(peerPort, localPort, peerSequence, initialSequence + 1U, static_cast<uint8>(tcpSyn | tcpAck), 100U);
	synAck.maximumSegmentSize = 1000U;
	VHAL_CHECK(Deliver(link, PeerSegment(macB, macA, addressB, addressA, synAck, 0x0300U)));
	host.Poll();

	std::size_t before = link.SentCount();
	std::array<uint8, 300U> bulk{};
	VHAL_CHECK(host.SendTcp(socket, bulk).IsOk());
	host.Poll();
	std::size_t dataFrames = 0U;
	for (std::size_t index = before; index < link.SentCount(); index++) {
		if (!SentIsTcp(link, index) || ReadBe16(link.SentFrame(index), 16U) == 40U) {
			continue;
		}

		VHAL_CHECK(ReadBe16(link.SentFrame(index), 16U) - 40U <= 100U);
		dataFrames++;
	}

	VHAL_CHECK(dataFrames > 0U);
}


// The opening of a connection up to its SYN: the handshake's first frame is ours, so the test takes its port and its initial sequence number.
static void OpenToSyn(TcpInterfaceOneWithoutTimeWait& host, SimulatedLink& link, TcpIp::TcpSocket& socket, uint16& localPort, uint32& initialSequence) {
	Result<TcpIp::TcpSocket> opened = host.ConnectTcp(Endpoint{ addressB, peerPort }, TcpIp::TcpSocketSettings{});
	VHAL_CHECK(opened.IsOk());
	socket = opened.Value();
	VHAL_CHECK(link.Inject(ArpReplyFrame(macB, addressB, macA, addressA)) == ResultStatus::ok);
	host.Poll();
	std::size_t syn = LastSentTcpIndex(link);
	localPort = SentSourcePort(link, syn);
	initialSequence = SentSequence(link, syn);
}


// An ACK that acknowledges our SYN but has no SYN flag does not establish the connection in SYN-SENT (RFC 9293 section 3.10.7.3: the SYN is what
// the segment must carry to be taken there). The connection stays in SYN-SENT.
static void AckWithoutSynDoesNotEstablishSynSent() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceOneWithoutTimeWait host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	TcpIp::TcpSocket socket;
	uint16 localPort = 0U;
	uint32 initialSequence = 0U;
	OpenToSyn(host, link, socket, localPort, initialSequence);

	TcpIp::TcpSegment ack = MakeSegment(peerPort, localPort, peerSequence, initialSequence + 1U, tcpAck, 4096U);
	VHAL_CHECK(Deliver(link, PeerSegment(macB, macA, addressB, addressA, ack, 0x0300U)));
	host.Poll();
	Result<TcpIp::TcpStatus> status = host.StatusOf(socket);
	VHAL_CHECK(status.IsOk());
	VHAL_CHECK(status.Value().state == TcpIp::TcpState::synSent);
}


// The text that comes with the SYN,ACK is received after the handshake (RFC 9293 section 3.10.7.3: the text of the segment is processed as in the
// established state), so the application reads it with the next ReceiveTcp.
static void SynAckTextIsReceived() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceOneWithoutTimeWait host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	TcpIp::TcpSocket socket;
	uint16 localPort = 0U;
	uint32 initialSequence = 0U;
	OpenToSyn(host, link, socket, localPort, initialSequence);

	TcpIp::TcpSegment synAck = MakeSegment(peerPort, localPort, peerSequence, initialSequence + 1U, static_cast<uint8>(tcpSyn | tcpAck), 4096U);
	synAck.maximumSegmentSize = 1000U;
	synAck.data = std::span<const uint8>(helloBytes);
	VHAL_CHECK(Deliver(link, PeerSegment(macB, macA, addressB, addressA, synAck, 0x0300U)));
	host.Poll();

	std::array<uint8, 16U> buffer{};
	Result<uint32> read = host.ReceiveTcp(socket, buffer);
	VHAL_CHECK(read.IsOk());
	VHAL_CHECK_EQ(read.Value(), 5U);
	VHAL_CHECK(std::equal(helloBytes.begin(), helloBytes.end(), buffer.begin()));
}


int main() {
	LifeOfAConnectionByteForByte();
	SynAckWindowLimitsTheFirstSend();
	AckWithoutSynDoesNotEstablishSynSent();
	SynAckTextIsReceived();
	ClosedPortAnswersWithReset();
	NoResetForBroadcastOrGroup();
	UdpSendsWhileTcpWaits();
	WithoutTcpASegmentIsUnsupported();
	return VhalCheck::Finish("TestInterfaceTcpClient");
}
