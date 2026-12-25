#include "TcpInterfaceTestSupport.h"
#include "TcpMemoryTestAccess.h"
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/TcpSegment.h>
#include <Protocols/Network/TcpIp/TcpSequence.h>
#include <Protocols/Network/TcpIp/TcpSocket.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <array>
#include <cstddef>
#include <span>


// The TIME-WAIT table of the TCP module (TcpTimeWait()) over the simulated wire. A connection whose handle was let go moves into the table once
// its last output is out, so its slot is free at once. The peers are scripted with the codecs. Where a rule is a frame, the test reads the frame
// byte by byte; where it is the table's entry, the test asks ConnectTcp for the port of the entry, which is refused while the entry is there.
using namespace InterfaceTest;


inline constexpr uint16 serverPort = 80U;
inline constexpr uint32 timeWaitPeerIsn = 20480U;
// The peer's new initial sequence number for a reopening SYN: above the peer's old RCV.NXT (timeWaitPeerIsn + 2), as RFC 6191 requires.
inline constexpr uint32 peerNewIsn = 100000U;
inline constexpr Ipv4Address movedAddress(192, 168, 1, 20);
inline constexpr Endpoint peerEndpoint{ addressB, peerPort };
inline constexpr Endpoint otherPeerEndpoint{ addressB, 40001U };


// The builders of the tests. Each one is a named function, as the builders of InterfaceTestSupport.h are.
inline constexpr auto BuildTimeWaitOne() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(1U).Statistics();
}


inline constexpr auto BuildTimeWaitTwoConnectionsOneEntry() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(2U).TcpTimeWait(1U);
}


inline constexpr auto BuildTimeWaitServer() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(2U).TcpListeners(1U).Statistics();
}


inline constexpr auto BuildTimeWaitServerOneSlot() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(1U).TcpListeners(1U);
}


inline constexpr auto BuildTimeWaitShortLifetime() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(1U).TcpMaximumSegmentLifetimeMs(1000U);
}


inline constexpr auto BuildTimeWaitMaximum() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(1U).TcpTimeWait(255U);
}


// Three connections and a table of two entries: the third close finds the table full.
inline constexpr auto BuildTimeWaitTwoEntries() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(3U).TcpTimeWait(2U);
}


using TimeWaitMaximum = TcpIp::Interface<&BuildTimeWaitMaximum>;
using TimeWaitTwoEntries = TcpIp::Interface<&BuildTimeWaitTwoEntries>;
using TimeWaitOne = TcpIp::Interface<&BuildTimeWaitOne>;
using TimeWaitTwoConnectionsOneEntry = TcpIp::Interface<&BuildTimeWaitTwoConnectionsOneEntry>;
using TimeWaitServer = TcpIp::Interface<&BuildTimeWaitServer>;
using TimeWaitServerOneSlot = TcpIp::Interface<&BuildTimeWaitServerOneSlot>;
using TimeWaitShortLifetime = TcpIp::Interface<&BuildTimeWaitShortLifetime>;


// True when a handle is stale: StatusOf refuses it with notExist.
template <typename HostType>
static bool IsStale(const HostType& host, TcpIp::TcpSocket socket) {
	Result<TcpIp::TcpStatus> status = host.StatusOf(socket);
	return status.IsErr() && status.Error() == ResultStatus::notExist;
}


// Opens a connection to a peer whose MAC address is already in the ARP cache, so the SYN is the next frame. OpenScripted assumes an ARP request
// first, and it is for the first connection of a host only.
template <typename HostType>
static TcpIp::TcpSocket OpenKnownPeer(HostType& host, SimulatedLink& link, Endpoint peer, uint32 peerIsn, uint16& localPort, uint32& localSequence) {
	Result<TcpIp::TcpSocket> handle = host.ConnectTcp(peer, TcpIp::TcpSocketSettings{});
	VHAL_CHECK(handle.IsOk());
	std::size_t syn = LastSentTcpIndex(link);
	VHAL_CHECK_EQ(SentFlags(link, syn), tcpSyn);
	localPort = SentSourcePort(link, syn);
	localSequence = SentSequence(link, syn);
	TcpIp::TcpSegment synAck = MakeSegment(peer.port, localPort, peerIsn, localSequence + 1U, static_cast<uint8>(tcpSyn | tcpAck), 4096U);
	synAck.maximumSegmentSize = 1460U;
	VHAL_CHECK(Deliver(link, PeerSegment(macB, macA, peer.address, addressA, synAck, 0x0300U)));
	host.Poll();
	return handle.Value();
}


// The ACK of the peer for our FIN, or for any segment of ours: the peer's next byte and the next byte that we send.
static TestFrame PeerAck(Endpoint peer, uint16 hostPort, uint32 peerNext, uint32 hostNext) {
	return PeerFrame(peer, macB, macA, addressA, hostPort, peerNext, hostNext, tcpAck, 4096U);
}


// The port that a ConnectTcp to the peer names: refused with addressAlreadyInUse while an entry of the table holds its four-tuple.
template <typename HostType>
static ResultStatus ConnectWithPort(HostType& host, uint16 localPort, Endpoint peer) {
	TcpIp::TcpSocketSettings settings;
	settings.localPort = localPort;
	Result<TcpIp::TcpSocket> opened = host.ConnectTcp(peer, settings);
	if (opened.IsErr()) {
		return opened.Error();
	}

	return ResultStatus::ok;
}


// Opens a connection to peer with the scripted handshake, and closes it from our side: the peer's ACK of our FIN comes, so the connection is in
// FIN-WAIT-2 with its handle let go, and the table holds its four-tuple. Out: our port, our initial sequence number and the peer's next byte.
template <typename HostType>
static void OpenAndCloseFirst(HostType& host, SimulatedLink& link, Endpoint peer, uint32 peerIsn, uint16& localPort, uint32& localSequence, uint32& peerNext) {
	TcpIp::TcpSocket socket = OpenScripted(host, link, peer, macB, peerIsn, 4096U, 1460U, TcpIp::TcpSocketSettings{}, localPort, localSequence);
	VHAL_CHECK(socket.IsValid());
	VHAL_CHECK_EQ(host.CloseTcp(socket), ResultStatus::ok);
	std::size_t fin = LastSentTcpIndex(link);
	VHAL_CHECK_EQ(SentFlags(link, fin), static_cast<uint8>(tcpFin | tcpAck));
	VHAL_CHECK_EQ(SentSequence(link, fin), localSequence + 1U);
	peerNext = peerIsn + 1U;
	VHAL_CHECK(Deliver(link, PeerAck(peer, localPort, peerNext, localSequence + 2U)));
	host.Poll();
}


// The peer's FIN with the ACK of our FIN. The table takes the FIN, and an ACK of it goes out, from the next poll on.
static bool DeliverPeerFin(SimulatedLink& link, Endpoint peer, uint16 localPort, uint32 peerNext, uint32 hostNext) {
	return Deliver(link, PeerFrame(peer, macB, macA, addressA, localPort, peerNext, hostNext, static_cast<uint8>(tcpFin | tcpAck), 4096U));
}


// RFC 9293 section 3.6: a connection that closes first gives its slot back at once, once the peer's ACK of our FIN has come. The slot takes the
// next connection, and the old handle is stale.
static void SlotIsFreeAtOnceAfterOurClose() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TimeWaitOne host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	uint16 localPort = 0U;
	uint32 localSequence = 0U;
	uint32 peerNext = 0U;
	TcpIp::TcpSocket socket = OpenScripted(host, link, peerEndpoint, macB, timeWaitPeerIsn, 4096U, 1460U, TcpIp::TcpSocketSettings{}, localPort, localSequence);
	VHAL_CHECK(socket.IsValid());
	VHAL_CHECK_EQ(host.CloseTcp(socket), ResultStatus::ok);
	VHAL_CHECK(IsStale(host, socket));

	// Before the peer's ACK the slot is still held: our FIN waits in FIN-WAIT-1.
	Result<TcpIp::TcpSocket> early = host.ConnectTcp(peerEndpoint, TcpIp::TcpSocketSettings{});
	VHAL_CHECK(early.IsErr());
	VHAL_CHECK_EQ(early.Error(), ResultStatus::busy);

	peerNext = timeWaitPeerIsn + 1U;
	VHAL_CHECK(Deliver(link, PeerAck(peerEndpoint, localPort, peerNext, localSequence + 2U)));
	host.Poll();
	Result<TcpIp::TcpSocket> next = host.ConnectTcp(peerEndpoint, TcpIp::TcpSocketSettings{});
	VHAL_CHECK(next.IsOk());
	Result<TcpIp::TcpStatus> status = host.StatusOf(next.Value());
	VHAL_CHECK(status.IsOk());
	VHAL_CHECK(status.Value().state == TcpIp::TcpState::synSent);
}


// The last ACK of a connection that the application let go goes out before its slot moves. The link refuses that ACK, so the slot waits; once the
// link takes frames again, the next poll sends the ACK, and only then the slot is free.
static void LastAckIsSentBeforeTheSlotMoves() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TimeWaitOne host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	uint16 localPort = 0U;
	uint32 localSequence = 0U;
	TcpIp::TcpSocket socket = OpenScripted(host, link, peerEndpoint, macB, timeWaitPeerIsn, 4096U, 1460U, TcpIp::TcpSocketSettings{}, localPort, localSequence);
	VHAL_CHECK(socket.IsValid());
	VHAL_CHECK_EQ(host.ShutdownTcp(socket), ResultStatus::ok);
	VHAL_CHECK(Deliver(link, PeerAck(peerEndpoint, localPort, timeWaitPeerIsn + 1U, localSequence + 2U)));
	host.Poll();

	// The peer's FIN arrives while the handle is still held: TIME-WAIT begins and its ACK is owed. The link refuses the ACK, and the handle is let go.
	link.SetUp(false);
	VHAL_CHECK(DeliverPeerFin(link, peerEndpoint, localPort, timeWaitPeerIsn + 1U, localSequence + 2U));
	host.Poll();
	VHAL_CHECK_EQ(host.CloseTcp(socket), ResultStatus::ok);
	Result<TcpIp::TcpSocket> waiting = host.ConnectTcp(peerEndpoint, TcpIp::TcpSocketSettings{});
	VHAL_CHECK(waiting.IsErr());
	VHAL_CHECK_EQ(waiting.Error(), ResultStatus::busy);

	link.SetUp(true);
	std::size_t sentBefore = link.SentCount();
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), sentBefore + 1U);
	std::size_t ack = LastSentTcpIndex(link);
	VHAL_CHECK_EQ(SentFlags(link, ack), tcpAck);
	VHAL_CHECK_EQ(SentSequence(link, ack), localSequence + 2U);
	VHAL_CHECK_EQ(SentAcknowledgment(link, ack), timeWaitPeerIsn + 2U);
	Result<TcpIp::TcpSocket> moved = host.ConnectTcp(peerEndpoint, TcpIp::TcpSocketSettings{});
	VHAL_CHECK(moved.IsOk());
}


// A released connection in FIN-WAIT-2 hands its slot to the table, and the table takes the peer's FIN. The ACK answers with <SEQ=SND.NXT>
// <ACK=RCV.NXT+1> and the window that we advertised last, and the four-tuple stays in use for 2 MSL from that FIN.
static void FinWait2ReleasedTakesThePeerFin() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TimeWaitOne host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	uint16 localPort = 0U;
	uint32 localSequence = 0U;
	uint32 peerNext = 0U;
	OpenAndCloseFirst(host, link, peerEndpoint, timeWaitPeerIsn, localPort, localSequence, peerNext);

	std::size_t before = link.SentCount();
	VHAL_CHECK(DeliverPeerFin(link, peerEndpoint, localPort, peerNext, localSequence + 2U));
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), before + 1U);
	std::size_t ack = LastSentTcpIndex(link);
	VHAL_CHECK_EQ(SentFlags(link, ack), tcpAck);
	VHAL_CHECK_EQ(SentSequence(link, ack), localSequence + 2U);
	VHAL_CHECK_EQ(SentAcknowledgment(link, ack), peerNext + 1U);
	VHAL_CHECK_EQ(SentWindow(link, ack), 2047U);
	VHAL_CHECK(DestinationOf(link.SentFrame(ack)) == macB);
	VHAL_CHECK_EQ(ConnectWithPort(host, localPort, peerEndpoint), ResultStatus::addressAlreadyInUse);
}


// A peer may send its last text again together with its FIN in one segment. The text is old and lies before RCV.NXT, and the FIN is new: the table
// takes the FIN and acknowledges it, and does not only acknowledge the old text.
static void FinWait2ReleasedTakesTheFinBehindOldText() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TimeWaitOne host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	uint16 localPort = 0U;
	uint32 localSequence = 0U;
	uint32 peerNext = 0U;
	OpenAndCloseFirst(host, link, peerEndpoint, timeWaitPeerIsn, localPort, localSequence, peerNext);

	std::array<uint8, 1> text{ 'x' };
	TcpIp::TcpSegment last = MakeSegment(peerPort, localPort, peerNext - 1U, localSequence + 2U, static_cast<uint8>(tcpAck | tcpFin), 4096U);
	last.data = std::span<const uint8>(text);
	std::size_t before = link.SentCount();
	VHAL_CHECK(Deliver(link, PeerSegment(macB, macA, addressB, addressA, last, 0x0402U)));
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), before + 1U);
	std::size_t ack = LastSentTcpIndex(link);
	VHAL_CHECK_EQ(SentFlags(link, ack), tcpAck);
	VHAL_CHECK_EQ(SentAcknowledgment(link, ack), peerNext + 1U);
}


// The data of the peer after the table has taken its connection draws a RST, as a released connection does (RFC 1122 section 4.2.2.13). The RST
// carries SND.NXT and goes to the frame's source MAC, and the entry is gone after it.
static void FinWait2ReleasedResetsPeerText() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TimeWaitOne host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	uint16 localPort = 0U;
	uint32 localSequence = 0U;
	uint32 peerNext = 0U;
	OpenAndCloseFirst(host, link, peerEndpoint, timeWaitPeerIsn, localPort, localSequence, peerNext);

	std::array<uint8, 1> text{ 'x' };
	TcpIp::TcpSegment data = MakeSegment(peerPort, localPort, peerNext, localSequence + 2U, static_cast<uint8>(tcpAck | tcpPsh), 4096U);
	data.data = std::span<const uint8>(text);
	std::size_t before = link.SentCount();
	VHAL_CHECK(Deliver(link, PeerSegment(macB, macA, addressB, addressA, data, 0x0401U)));
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), before + 1U);
	std::size_t reset = LastSentTcpIndex(link);
	VHAL_CHECK_EQ(SentFlags(link, reset), tcpRst);
	VHAL_CHECK_EQ(SentSequence(link, reset), localSequence + 2U);
	VHAL_CHECK(DestinationOf(link.SentFrame(reset)) == macB);
	VHAL_CHECK_EQ(ConnectWithPort(host, localPort, peerEndpoint), ResultStatus::ok);
}


// RFC 9293 section 3.10.7.4, second step, TIME-WAIT: a RST inside the window that is not at RCV.NXT gets the ACK and leaves the entry; a RST with the
// exact RCV.NXT removes the entry and is not answered.
static void TimeWaitResetWithExactSequenceRemoves() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TimeWaitOne host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	uint16 localPort = 0U;
	uint32 localSequence = 0U;
	uint32 peerNext = 0U;
	OpenAndCloseFirst(host, link, peerEndpoint, timeWaitPeerIsn, localPort, localSequence, peerNext);
	VHAL_CHECK(DeliverPeerFin(link, peerEndpoint, localPort, peerNext, localSequence + 2U));
	host.Poll();
	std::size_t before = link.SentCount();
	uint32 receiveNext = peerNext + 1U;

	VHAL_CHECK(Deliver(link, PeerFrame(peerEndpoint, macB, macA, addressA, localPort, receiveNext + 1U, 0U, tcpRst, 0U)));
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), before + 1U);
	VHAL_CHECK_EQ(SentFlags(link, LastSentTcpIndex(link)), tcpAck);
	VHAL_CHECK_EQ(SentAcknowledgment(link, LastSentTcpIndex(link)), receiveNext);
	VHAL_CHECK_EQ(ConnectWithPort(host, localPort, peerEndpoint), ResultStatus::addressAlreadyInUse);

	VHAL_CHECK(Deliver(link, PeerFrame(peerEndpoint, macB, macA, addressA, localPort, receiveNext, 0U, tcpRst, 0U)));
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), before + 1U);
	VHAL_CHECK_EQ(ConnectWithPort(host, localPort, peerEndpoint), ResultStatus::ok);
}


// RFC 9293 section 3.10.7.4, TIME-WAIT: a segment that is not acceptable gets <SEQ=SND.NXT><ACK=RCV.NXT>, and a segment with no SYN, FIN or text
// (a bare ACK) is never answered, so two stacks cannot answer each other for ever. The answer goes to the source MAC of the frame, which the ARP
// cache does not hold for it, and it counts in segmentsSent.
static void TimeWaitAnswersWithAckAndNeverAnswersAnAck() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TimeWaitOne host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	uint16 localPort = 0U;
	uint32 localSequence = 0U;
	uint32 peerNext = 0U;
	OpenAndCloseFirst(host, link, peerEndpoint, timeWaitPeerIsn, localPort, localSequence, peerNext);
	VHAL_CHECK(DeliverPeerFin(link, peerEndpoint, localPort, peerNext, localSequence + 2U));
	host.Poll();
	uint32 receiveNext = peerNext + 1U;
	std::size_t before = link.SentCount();
	TcpIp::TcpStatistics statisticsBefore = host.GetTcpStatistics();

	VHAL_CHECK(Deliver(link, PeerAck(peerEndpoint, localPort, receiveNext, localSequence + 2U)));
	host.Poll();
	VHAL_CHECK(Deliver(link, PeerAck(peerEndpoint, localPort, receiveNext + 40U, localSequence + 2U)));
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), before);

	std::array<uint8, 1> text{ 'x' };
	TcpIp::TcpSegment data = MakeSegment(peerPort, localPort, peerNext, localSequence + 2U, static_cast<uint8>(tcpAck | tcpPsh), 4096U);
	data.data = std::span<const uint8>(text);
	VHAL_CHECK(Deliver(link, PeerSegment(macX, macA, addressB, addressA, data, 0x0402U)));
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), before + 1U);
	std::size_t ack = LastSentTcpIndex(link);
	VHAL_CHECK_EQ(SentFlags(link, ack), tcpAck);
	VHAL_CHECK_EQ(SentSequence(link, ack), localSequence + 2U);
	VHAL_CHECK_EQ(SentAcknowledgment(link, ack), receiveNext);
	VHAL_CHECK_EQ(SentWindow(link, ack), 2047U);
	VHAL_CHECK(DestinationOf(link.SentFrame(ack)) == macX);

	VHAL_CHECK(Deliver(link, PeerFrame(peerEndpoint, macB, macA, addressA, localPort, 0U, 0U, tcpRst, 0U)));
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), before + 1U);

	TcpIp::TcpStatistics statisticsAfter = host.GetTcpStatistics();
	VHAL_CHECK_EQ(statisticsAfter.segmentsSent - statisticsBefore.segmentsSent, 1U);
	VHAL_CHECK_EQ(statisticsAfter.segmentsReceived - statisticsBefore.segmentsReceived, 4U);
}


// Two connections to one peer, with one entry: the second entry replaces the first, the oldest one, when the table is full. The replaced four-tuple
// is free at once, and the newer one is in use.
static void FullTableReplacesTheOldestEntry() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TimeWaitTwoConnectionsOneEntry host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	uint16 firstPort = 0U;
	uint32 firstSequence = 0U;
	TcpIp::TcpSocket first = OpenScripted(host, link, peerEndpoint, macB, timeWaitPeerIsn, 4096U, 1460U, TcpIp::TcpSocketSettings{}, firstPort, firstSequence);
	VHAL_CHECK(first.IsValid());
	VHAL_CHECK_EQ(host.CloseTcp(first), ResultStatus::ok);
	VHAL_CHECK(Deliver(link, PeerAck(peerEndpoint, firstPort, timeWaitPeerIsn + 1U, firstSequence + 2U)));
	host.Poll();

	uint16 secondPort = 0U;
	uint32 secondSequence = 0U;
	TcpIp::TcpSocket second = OpenKnownPeer(host, link, peerEndpoint, 30000U, secondPort, secondSequence);
	VHAL_CHECK(second.IsValid());
	VHAL_CHECK(secondPort != firstPort);
	VHAL_CHECK_EQ(host.CloseTcp(second), ResultStatus::ok);
	VHAL_CHECK(Deliver(link, PeerAck(peerEndpoint, secondPort, 30001U, secondSequence + 2U)));
	host.Poll();

	VHAL_CHECK_EQ(ConnectWithPort(host, secondPort, peerEndpoint), ResultStatus::addressAlreadyInUse);
	VHAL_CHECK_EQ(ConnectWithPort(host, firstPort, peerEndpoint), ResultStatus::ok);
}


// RFC 9293 section 3.10.7.4 and RFC 6191: a SYN after RCV.NXT to the port of a listener reopens the four-tuple. The new initial sequence number lies
// after the entry's SND.NXT, and the entry is replaced by the new connection. The clock has moved on, so the clock-driven number is taken.
static void ReopenedSynTakesTheClockNumberAfterOldSendNext() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TimeWaitServer host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	Result<TcpIp::TcpListener> listener = host.ListenTcp(serverPort);
	VHAL_CHECK(listener.IsOk());
	LearnPeer(host, link, peerEndpoint, macB);
	VHAL_CHECK(Deliver(link, PeerFrame(peerEndpoint, macB, macA, addressA, serverPort, timeWaitPeerIsn, 0U, tcpSyn, 4000U)));
	host.Poll();
	std::size_t synAck = LastSentTcpIndex(link);
	uint32 firstIsn = SentSequence(link, synAck);
	VHAL_CHECK(Deliver(link, PeerAck(peerEndpoint, serverPort, timeWaitPeerIsn + 1U, firstIsn + 1U)));
	host.Poll();
	Result<TcpIp::TcpSocket> accepted = host.AcceptTcp(listener.Value());
	VHAL_CHECK(accepted.IsOk());
	VHAL_CHECK_EQ(host.CloseTcp(accepted.Value()), ResultStatus::ok);
	VHAL_CHECK(Deliver(link, PeerAck(peerEndpoint, serverPort, timeWaitPeerIsn + 1U, firstIsn + 2U)));
	host.Poll();
	VHAL_CHECK(DeliverPeerFin(link, peerEndpoint, serverPort, timeWaitPeerIsn + 1U, firstIsn + 2U));
	host.Poll();
	uint32 oldSendNext = firstIsn + 2U;

	simulatedNowMs = 6000U;
	VHAL_CHECK(Deliver(link, PeerFrame(peerEndpoint, macB, macA, addressA, serverPort, peerNewIsn, 0U, tcpSyn, 4000U)));
	host.Poll();
	std::size_t reopened = LastSentTcpIndex(link);
	VHAL_CHECK_EQ(SentFlags(link, reopened), static_cast<uint8>(tcpSyn | tcpAck));
	VHAL_CHECK_EQ(SentAcknowledgment(link, reopened), peerNewIsn + 1U);
	uint32 newIsn = SentSequence(link, reopened);
	VHAL_CHECK(TcpIp::TcpSequence::Before(oldSendNext, newIsn));
	VHAL_CHECK_EQ(newIsn, firstIsn + 1250000U);
	// The reopened connection took over the entry, so the table keeps none for the four-tuple (RFC 9293 section 3.10.7.4, RFC 6191).
	for (const TcpIp::TcpTimeWaitEntry& entry : TcpIp::TcpMemoryTestAccess::TimeWaitEntries(host)) {
		VHAL_CHECK(!entry.used);
	}
}


// The same reopening at the same clock time: the clock-driven number is then the old one, which does not lie after SND.NXT, so the new number is
// SND.NXT plus the step of TcpTimeWaitTable (65536), as RFC 6191 asks for a number beyond the old sequence space.
static void ReopenedSynAtTheSameClockGetsTheFloor() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TimeWaitServer host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	Result<TcpIp::TcpListener> listener = host.ListenTcp(serverPort);
	VHAL_CHECK(listener.IsOk());
	LearnPeer(host, link, peerEndpoint, macB);
	VHAL_CHECK(Deliver(link, PeerFrame(peerEndpoint, macB, macA, addressA, serverPort, timeWaitPeerIsn, 0U, tcpSyn, 4000U)));
	host.Poll();
	uint32 firstIsn = SentSequence(link, LastSentTcpIndex(link));
	VHAL_CHECK(Deliver(link, PeerAck(peerEndpoint, serverPort, timeWaitPeerIsn + 1U, firstIsn + 1U)));
	host.Poll();
	Result<TcpIp::TcpSocket> accepted = host.AcceptTcp(listener.Value());
	VHAL_CHECK(accepted.IsOk());
	VHAL_CHECK_EQ(host.CloseTcp(accepted.Value()), ResultStatus::ok);
	VHAL_CHECK(Deliver(link, PeerAck(peerEndpoint, serverPort, timeWaitPeerIsn + 1U, firstIsn + 2U)));
	host.Poll();
	VHAL_CHECK(DeliverPeerFin(link, peerEndpoint, serverPort, timeWaitPeerIsn + 1U, firstIsn + 2U));
	host.Poll();

	VHAL_CHECK(Deliver(link, PeerFrame(peerEndpoint, macB, macA, addressA, serverPort, peerNewIsn, 0U, tcpSyn, 4000U)));
	host.Poll();
	std::size_t reopened = LastSentTcpIndex(link);
	VHAL_CHECK_EQ(SentFlags(link, reopened), static_cast<uint8>(tcpSyn | tcpAck));
	VHAL_CHECK_EQ(SentSequence(link, reopened), firstIsn + 2U + 65536U);
}


// A reopening SYN finds no room (the one slot is taken by another peer's connection that nobody accepted): it is dropped in silence, and the entry
// stays, so the four-tuple is still in use and the peer's retry finds the entry again.
static void ReopeningSynWithoutRoomIsDropped() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TimeWaitServerOneSlot host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	Result<TcpIp::TcpListener> listener = host.ListenTcp(serverPort);
	VHAL_CHECK(listener.IsOk());
	LearnPeer(host, link, peerEndpoint, macB);
	VHAL_CHECK(Deliver(link, PeerFrame(peerEndpoint, macB, macA, addressA, serverPort, timeWaitPeerIsn, 0U, tcpSyn, 4000U)));
	host.Poll();
	uint32 firstIsn = SentSequence(link, LastSentTcpIndex(link));
	VHAL_CHECK(Deliver(link, PeerAck(peerEndpoint, serverPort, timeWaitPeerIsn + 1U, firstIsn + 1U)));
	host.Poll();
	Result<TcpIp::TcpSocket> accepted = host.AcceptTcp(listener.Value());
	VHAL_CHECK(accepted.IsOk());
	VHAL_CHECK_EQ(host.CloseTcp(accepted.Value()), ResultStatus::ok);
	VHAL_CHECK(Deliver(link, PeerAck(peerEndpoint, serverPort, timeWaitPeerIsn + 1U, firstIsn + 2U)));
	host.Poll();
	VHAL_CHECK(DeliverPeerFin(link, peerEndpoint, serverPort, timeWaitPeerIsn + 1U, firstIsn + 2U));
	host.Poll();

	// The other peer takes the only slot with a SYN that nobody accepts.
	VHAL_CHECK(Deliver(link, PeerFrame(otherPeerEndpoint, macB, macA, addressA, serverPort, 1000U, 0U, tcpSyn, 4000U)));
	host.Poll();
	VHAL_CHECK_EQ(SentFlags(link, LastSentTcpIndex(link)), static_cast<uint8>(tcpSyn | tcpAck));

	std::size_t before = link.SentCount();
	VHAL_CHECK(Deliver(link, PeerFrame(peerEndpoint, macB, macA, addressA, serverPort, peerNewIsn, 0U, tcpSyn, 4000U)));
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), before);
	VHAL_CHECK_EQ(ConnectWithPort(host, serverPort, peerEndpoint), ResultStatus::addressAlreadyInUse);
}


// A SYN after RCV.NXT to a port without a listener is not a reopening: the entry answers it as any segment that is not acceptable, with an ACK,
// and never with a RST.
static void SynWithoutListenerIsAnsweredWithAck() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TimeWaitOne host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	uint16 localPort = 0U;
	uint32 localSequence = 0U;
	uint32 peerNext = 0U;
	OpenAndCloseFirst(host, link, peerEndpoint, timeWaitPeerIsn, localPort, localSequence, peerNext);
	VHAL_CHECK(DeliverPeerFin(link, peerEndpoint, localPort, peerNext, localSequence + 2U));
	host.Poll();
	uint32 receiveNext = peerNext + 1U;

	std::size_t before = link.SentCount();
	VHAL_CHECK(Deliver(link, PeerFrame(peerEndpoint, macB, macA, addressA, localPort, peerNewIsn, 0U, tcpSyn, 4000U)));
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), before + 1U);
	std::size_t ack = LastSentTcpIndex(link);
	VHAL_CHECK_EQ(SentFlags(link, ack), tcpAck);
	VHAL_CHECK_EQ(SentSequence(link, ack), localSequence + 2U);
	VHAL_CHECK_EQ(SentAcknowledgment(link, ack), receiveNext);
}


// The entry lasts 2 MSL, here 2 seconds, from the FIN that the table took. The clock starts 1024 ms before the wrap of 2^32, so the expiry falls after
// the wrap: the entry is in use at 1999 ms, and it is gone at 2000 ms, when ConnectTcp asks for its port.
static void EntryExpiresAcrossTheWrapOfTheClock() {
	simulatedNowMs = 0xFFFFFC00U;
	SimulatedLink link(macA);
	TimeWaitShortLifetime host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	uint16 localPort = 0U;
	uint32 localSequence = 0U;
	uint32 peerNext = 0U;
	OpenAndCloseFirst(host, link, peerEndpoint, timeWaitPeerIsn, localPort, localSequence, peerNext);
	VHAL_CHECK(DeliverPeerFin(link, peerEndpoint, localPort, peerNext, localSequence + 2U));
	host.Poll();

	simulatedNowMs = 0xFFFFFC00U + 1999U;
	VHAL_CHECK_EQ(ConnectWithPort(host, localPort, peerEndpoint), ResultStatus::addressAlreadyInUse);
	simulatedNowMs = 0xFFFFFC00U + 2000U;
	VHAL_CHECK_EQ(ConnectWithPort(host, localPort, peerEndpoint), ResultStatus::ok);
}


// The ephemeral search skips the port of an entry for the same remote end. The first connection takes the first port of the search; once its entry
// holds that port, the next connection to the same peer takes another one.
static void EphemeralSearchSkipsTheEntries() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TimeWaitOne host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	uint16 localPort = 0U;
	uint32 localSequence = 0U;
	uint32 peerNext = 0U;
	OpenAndCloseFirst(host, link, peerEndpoint, timeWaitPeerIsn, localPort, localSequence, peerNext);
	VHAL_CHECK(DeliverPeerFin(link, peerEndpoint, localPort, peerNext, localSequence + 2U));
	host.Poll();

	Result<TcpIp::TcpSocket> next = host.ConnectTcp(peerEndpoint, TcpIp::TcpSocketSettings{});
	VHAL_CHECK(next.IsOk());
	std::size_t syn = LastSentTcpIndex(link);
	VHAL_CHECK_EQ(SentFlags(link, syn), tcpSyn);
	VHAL_CHECK(SentSourcePort(link, syn) != localPort);
}


// SetAddress to another address ends every entry, since the entries carry the address of the old one. The port of an old entry is free after it.
static void AddressChangeEmptiesTheEntries() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TimeWaitOne host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	uint16 localPort = 0U;
	uint32 localSequence = 0U;
	uint32 peerNext = 0U;
	OpenAndCloseFirst(host, link, peerEndpoint, timeWaitPeerIsn, localPort, localSequence, peerNext);
	VHAL_CHECK(DeliverPeerFin(link, peerEndpoint, localPort, peerNext, localSequence + 2U));
	host.Poll();
	VHAL_CHECK_EQ(ConnectWithPort(host, localPort, peerEndpoint), ResultStatus::addressAlreadyInUse);

	VHAL_CHECK_EQ(host.SetAddress(movedAddress, netmask24, noAddress), ResultStatus::ok);
	VHAL_CHECK_EQ(ConnectWithPort(host, localPort, peerEndpoint), ResultStatus::ok);
}


// The server of two stacks' worth of proof: one listener, two connections, and 50 clients one after another from the same port. The server closes
// first each time. Each client's SYN reopens the four-tuple of the one before, with an initial sequence number after its SND.NXT, and the whole run
// takes 500 ms of simulated time, far below 2 MSL.
static void FiftyClientsOneAfterAnotherOnOnePort() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TimeWaitServer host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	Result<TcpIp::TcpListener> listener = host.ListenTcp(serverPort);
	VHAL_CHECK(listener.IsOk());
	LearnPeer(host, link, peerEndpoint, macB);
	uint32 start = simulatedNowMs;
	uint32 previousSendNext = 0U;

	for (uint32 client = 0U; client < 50U; client++) {
		uint32 peerIsn = 1000U + client * 100000U;
		VHAL_CHECK(Deliver(link, PeerFrame(peerEndpoint, macB, macA, addressA, serverPort, peerIsn, 0U, tcpSyn, 4000U)));
		host.Poll();
		std::size_t synAck = LastSentTcpIndex(link);
		VHAL_CHECK_EQ(SentFlags(link, synAck), static_cast<uint8>(tcpSyn | tcpAck));
		VHAL_CHECK_EQ(SentAcknowledgment(link, synAck), peerIsn + 1U);
		uint32 ourIsn = SentSequence(link, synAck);
		if (client > 0U) {
			VHAL_CHECK(TcpIp::TcpSequence::Before(previousSendNext, ourIsn));
		}

		VHAL_CHECK(Deliver(link, PeerAck(peerEndpoint, serverPort, peerIsn + 1U, ourIsn + 1U)));
		host.Poll();
		Result<TcpIp::TcpSocket> accepted = host.AcceptTcp(listener.Value());
		VHAL_CHECK(accepted.IsOk());
		VHAL_CHECK_EQ(host.CloseTcp(accepted.Value()), ResultStatus::ok);
		VHAL_CHECK_EQ(SentFlags(link, LastSentTcpIndex(link)), static_cast<uint8>(tcpFin | tcpAck));
		VHAL_CHECK(Deliver(link, PeerAck(peerEndpoint, serverPort, peerIsn + 1U, ourIsn + 2U)));
		host.Poll();
		VHAL_CHECK(DeliverPeerFin(link, peerEndpoint, serverPort, peerIsn + 1U, ourIsn + 2U));
		host.Poll();
		VHAL_CHECK_EQ(SentFlags(link, LastSentTcpIndex(link)), tcpAck);
		previousSendNext = ourIsn + 2U;
		simulatedNowMs += 10U;
	}

	VHAL_CHECK(simulatedNowMs - start < 30000U);
	TcpIp::TcpStatistics statistics = host.GetTcpStatistics();
	VHAL_CHECK_EQ(statistics.connectionsAccepted, 50U);
}


// The acknowledgment number that a test sends: right is our SND.NXT, old lies 70000 below it, outside the 65535 bytes that a window can span, and
// future lies one above it.
enum class SentAck : uint8 {
	right,
	old,
	future,
	bound,
};


// The reply that a test expects from its entry.
enum class Reply : uint8 {
	none,
	ack,
	reset,
};


// A segment of the peer to an entry that waits for the peer's FIN (peerFinSeen false, FIN-WAIT-2 released) or that has taken it (TIME-WAIT).
// The segment starts seqOffset bytes after RCV.NXT, carries length bytes, and has an ACK flag when withAck is set. The entry's window is 2048 bytes
// past the peer's first byte, the free space of the receive ring when the connection opened. The test checks the reply and whether the entry stays.
static void CheckEntryAnswer(bool peerFinSeen, int32 seqOffset, uint16 length, SentAck ackKind, bool withAck, Reply expected, bool entryStays) {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TimeWaitOne host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	uint16 localPort = 0U;
	uint32 localSequence = 0U;
	uint32 peerNext = 0U;
	OpenAndCloseFirst(host, link, peerEndpoint, timeWaitPeerIsn, localPort, localSequence, peerNext);
	if (peerFinSeen) {
		VHAL_CHECK(DeliverPeerFin(link, peerEndpoint, localPort, peerNext, localSequence + 2U));
		host.Poll();
	}

	uint32 base = peerNext + (peerFinSeen ? 1U : 0U);
	uint32 sendNext = localSequence + 2U;
	uint32 ack = sendNext;
	if (ackKind == SentAck::old) {
		ack = sendNext - 70000U;
	} else if (ackKind == SentAck::future) {
		ack = sendNext + 1U;
	} else if (ackKind == SentAck::bound) {
		ack = sendNext - 65535U;
	}

	std::array<uint8, 4> payload{ 'a', 'b', 'c', 'd' };
	uint8 flags = withAck ? static_cast<uint8>(tcpAck | tcpPsh) : static_cast<uint8>(0U);
	TcpIp::TcpSegment segment = MakeSegment(peerPort, localPort, base + static_cast<uint32>(seqOffset), ack, flags, 4096U);
	segment.data = std::span<const uint8>(payload).first(length);
	std::size_t before = link.SentCount();
	VHAL_CHECK(Deliver(link, PeerSegment(macB, macA, addressB, addressA, segment, 0x0500U)));
	host.Poll();

	if (expected == Reply::none) {
		VHAL_CHECK_EQ(link.SentCount(), before);
	} else {
		VHAL_CHECK_EQ(link.SentCount(), before + 1U);
		std::size_t answer = LastSentTcpIndex(link);
		VHAL_CHECK_EQ(SentSequence(link, answer), sendNext);
		// The answer goes to the peer's port, the remote end of the entry, whether it is an ACK or a RST (RFC 9293 section 3.10.7.4).
		VHAL_CHECK_EQ(SentDestinationPort(link, answer), peerPort);
		if (expected == Reply::reset) {
			VHAL_CHECK_EQ(SentFlags(link, answer), tcpRst);
		} else {
			VHAL_CHECK_EQ(SentFlags(link, answer), tcpAck);
			VHAL_CHECK_EQ(SentAcknowledgment(link, answer), base);
			VHAL_CHECK_EQ(SentWindow(link, answer), 2048U - (peerFinSeen ? 1U : 0U));
		}
	}

	VHAL_CHECK_EQ(ConnectWithPort(host, localPort, peerEndpoint), entryStays ? ResultStatus::addressAlreadyInUse : ResultStatus::ok);
}


// The checks of an entry in the order of RFC 9293 section 3.10.7.4 for a segment with old, half old, new and beyond-window text, and for a segment
// without ACK or without text. New text inside the window draws a RST and ends the entry, when the acknowledgment number is right; the other
// segments that are not acceptable draw the ACK, and the entry stays.
static void EntryAnswersInTheOrderOfTheChecks(bool peerFinSeen) {
	int32 window = 2048 - (peerFinSeen ? 1 : 0);
	CheckEntryAnswer(peerFinSeen, -4, 4, SentAck::right, true, Reply::ack, true);
	CheckEntryAnswer(peerFinSeen, -4, 4, SentAck::old, true, Reply::ack, true);
	CheckEntryAnswer(peerFinSeen, -4, 4, SentAck::future, true, Reply::ack, true);
	CheckEntryAnswer(peerFinSeen, -2, 4, SentAck::right, true, Reply::reset, false);
	CheckEntryAnswer(peerFinSeen, -2, 4, SentAck::old, true, Reply::ack, true);
	CheckEntryAnswer(peerFinSeen, -2, 4, SentAck::future, true, Reply::ack, true);
	CheckEntryAnswer(peerFinSeen, 0, 4, SentAck::right, true, Reply::reset, false);
	CheckEntryAnswer(peerFinSeen, 0, 4, SentAck::old, true, Reply::ack, true);
	CheckEntryAnswer(peerFinSeen, 0, 4, SentAck::future, true, Reply::ack, true);
	CheckEntryAnswer(peerFinSeen, window, 4, SentAck::right, true, Reply::ack, true);
	CheckEntryAnswer(peerFinSeen, window, 4, SentAck::old, true, Reply::ack, true);
	CheckEntryAnswer(peerFinSeen, 0, 4, SentAck::right, false, Reply::none, true);
	CheckEntryAnswer(peerFinSeen, 0, 0, SentAck::right, true, Reply::none, true);
	CheckEntryAnswer(peerFinSeen, 0, 0, SentAck::old, true, Reply::none, true);
	// A bare segment (no SYN, no FIN, no text) that is not acceptable gets no answer, so two stacks in TIME-WAIT cannot answer each other (RFC 9293
	// section 3.10.7.4 with the rule of HandleTimeWait).
	CheckEntryAnswer(peerFinSeen, -4, 0, SentAck::right, true, Reply::none, true);
	// An unacceptable segment without ACK that carries text is answered with the ACK of the entry, as every other one is.
	CheckEntryAnswer(peerFinSeen, -4, 4, SentAck::right, false, Reply::ack, true);
	// An acknowledgment number exactly SND.NXT - 65535 lies outside (SND.NXT - 65535, SND.NXT] (RFC 5961 section 5): the text, which is new, is
	// answered with the ACK and not with a RST.
	CheckEntryAnswer(peerFinSeen, 0, 4, SentAck::bound, true, Reply::ack, true);
}


static void EntryAnswersInTheOrderOfTheChecksBeforeTheFin() {
	EntryAnswersInTheOrderOfTheChecks(false);
}


static void EntryAnswersInTheOrderOfTheChecksInTimeWait() {
	EntryAnswersInTheOrderOfTheChecks(true);
}


// RFC 9293 section 3.10.7.4, TIME-WAIT: a retransmitted FIN gets its ACK, and it does not restart the 2 MSL. The entry is taken at 1000 ms, and the
// second FIN comes at 50000 ms. The lifetime of the default builder is 2 MSL = 60 s, so the entry ends at 61000 ms, and a ConnectTcp then finds its
// port free.
static void FinAgainGetsItsAckAndNoMoreTime() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TimeWaitOne host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	uint16 localPort = 0U;
	uint32 localSequence = 0U;
	uint32 peerNext = 0U;
	OpenAndCloseFirst(host, link, peerEndpoint, timeWaitPeerIsn, localPort, localSequence, peerNext);
	VHAL_CHECK(DeliverPeerFin(link, peerEndpoint, localPort, peerNext, localSequence + 2U));
	host.Poll();

	simulatedNowMs = 50000U;
	std::size_t before = link.SentCount();
	VHAL_CHECK(DeliverPeerFin(link, peerEndpoint, localPort, peerNext, localSequence + 2U));
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), before + 1U);
	std::size_t ack = LastSentTcpIndex(link);
	VHAL_CHECK_EQ(SentFlags(link, ack), tcpAck);
	VHAL_CHECK_EQ(SentAcknowledgment(link, ack), peerNext + 1U);

	simulatedNowMs = 61000U;
	VHAL_CHECK_EQ(ConnectWithPort(host, localPort, peerEndpoint), ResultStatus::ok);
}


// Two stacks over a simulated wire. Our connection closes after it has taken the last text of the peer, and our ACK of that text is lost. The peer
// sends the text again, which is old for our entry, and our entry acknowledges it; the peer's FIN is then taken by the entry. No RST goes out.
static void Pump(TimeWaitOne& first, TimeWaitServerOneSlot& second, uint32 steps) {
	for (uint32 step = 0U; step < steps; step++) {
		simulatedNowMs += 10U;
		first.Poll();
		second.Poll();
	}
}


static std::size_t CountSentResets(const SimulatedLink& link, std::size_t from) {
	std::size_t count = 0U;
	for (std::size_t index = from; index < link.SentCount(); index++) {
		if (SentIsTcp(link, index) && SentFlags(link, index) == tcpRst) {
			count++;
		}
	}

	return count;
}


static void LostAckOfLastTextAfterOurCloseIsAnsweredFromTheTable() {
	simulatedNowMs = 1000U;
	SimulatedLink linkA(macA);
	SimulatedLink linkB(macB);
	SimulatedLink::Connect(linkA, linkB);
	TimeWaitOne a(linkA);
	TimeWaitServerOneSlot b(linkB);
	VHAL_CHECK_EQ(a.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	VHAL_CHECK_EQ(b.SetAddress(addressB, netmask24, noAddress), ResultStatus::ok);
	Result<TcpIp::TcpListener> listener = b.ListenTcp(serverPort);
	VHAL_CHECK(listener.IsOk());
	Result<TcpIp::TcpSocket> opened = a.ConnectTcp(Endpoint{ addressB, serverPort }, TcpIp::TcpSocketSettings{});
	VHAL_CHECK(opened.IsOk());
	Pump(a, b, 50U);
	Result<TcpIp::TcpSocket> accepted = b.AcceptTcp(listener.Value());
	VHAL_CHECK(accepted.IsOk());
	Result<TcpIp::TcpStatus> ours = a.StatusOf(opened.Value());
	VHAL_CHECK(ours.IsOk());
	VHAL_CHECK(ours.Value().state == TcpIp::TcpState::established);
	uint16 localPort = ours.Value().localPort;

	// The peer sends the last text. Our ACK of it is the next frame we send, and the link loses it.
	std::array<uint8, 4> text{ 'l', 'a', 's', 't' };
	VHAL_CHECK(b.SendTcp(accepted.Value(), text).IsOk());
	linkA.DropNextSent();
	a.Poll();
	std::array<uint8, 4> taken{};
	Result<uint32> received = a.ReceiveTcp(opened.Value(), taken);
	VHAL_CHECK(received.IsOk());
	VHAL_CHECK_EQ(received.Value(), 4U);

	// We close. The peer does not know that its text arrived, so it sends the text again: it is old for us, and it is acknowledged.
	std::size_t beforeClose = linkA.SentCount();
	VHAL_CHECK_EQ(a.CloseTcp(opened.Value()), ResultStatus::ok);
	Pump(a, b, 300U);
	VHAL_CHECK_EQ(CountSentResets(linkA, beforeClose), 0U);
	Result<TcpIp::TcpStatus> peer = b.StatusOf(accepted.Value());
	VHAL_CHECK(peer.IsOk());
	VHAL_CHECK(peer.Value().state == TcpIp::TcpState::closeWait);
	VHAL_CHECK_EQ(peer.Value().error, ResultStatus::ok);

	// The peer closes: the FIN is taken by the entry, which acknowledges it, and the four-tuple stays in use.
	VHAL_CHECK_EQ(b.CloseTcp(accepted.Value()), ResultStatus::ok);
	Pump(a, b, 50U);
	VHAL_CHECK_EQ(CountSentResets(linkA, beforeClose), 0U);
	VHAL_CHECK_EQ(ConnectWithPort(a, localPort, Endpoint{ addressB, serverPort }), ResultStatus::addressAlreadyInUse);
}


// Both ends open and close at one moment, so each stack holds an entry for the same connection. An old FIN for one of them gets its ACK, and that
// ACK reaches the entry of the other stack. The two entries must not answer each other: with the clock stopped the wire falls silent.
static void TwoEntriesOfOneConnectionDoNotAnswerEachOther() {
	simulatedNowMs = 1000U;
	SimulatedLink linkA(macA);
	SimulatedLink linkB(macB);
	SimulatedLink::Connect(linkA, linkB);
	TimeWaitOne a(linkA);
	TimeWaitOne b(linkB);
	VHAL_CHECK_EQ(a.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	VHAL_CHECK_EQ(b.SetAddress(addressB, netmask24, noAddress), ResultStatus::ok);
	constexpr Endpoint endA{ addressA, 5001U };
	constexpr Endpoint endB{ addressB, 5002U };
	auto poll = [&a, &b](uint32 rounds) -> void {
		for (uint32 round = 0U; round < rounds; round++) {
			a.Poll();
			b.Poll();
		}
	};
	poll(4U);

	TcpIp::TcpSocketSettings settings;
	settings.localPort = endA.port;
	Result<TcpIp::TcpSocket> openedA = a.ConnectTcp(endB, settings);
	settings.localPort = endB.port;
	Result<TcpIp::TcpSocket> openedB = b.ConnectTcp(endA, settings);
	VHAL_CHECK(openedA.IsOk());
	VHAL_CHECK(openedB.IsOk());
	poll(20U);
	VHAL_CHECK(a.StatusOf(openedA.Value()).Value().state == TcpIp::TcpState::established);

	VHAL_CHECK_EQ(a.CloseTcp(openedA.Value()), ResultStatus::ok);
	VHAL_CHECK_EQ(b.CloseTcp(openedB.Value()), ResultStatus::ok);
	std::size_t finOfB = LastSentTcpIndex(linkB);
	VHAL_CHECK((SentFlags(linkB, finOfB) & tcpFin) != 0U);
	TestFrame again;
	again.length = linkB.SentFrame(finOfB).size();
	std::ranges::copy(linkB.SentFrame(finOfB), again.bytes.begin());
	poll(20U);
	VHAL_CHECK_EQ(ConnectWithPort(a, endA.port, endB), ResultStatus::addressAlreadyInUse);
	VHAL_CHECK_EQ(ConnectWithPort(b, endB.port, endA), ResultStatus::addressAlreadyInUse);

	std::size_t sentA = CountSentTcp(linkA);
	std::size_t sentB = CountSentTcp(linkB);
	VHAL_CHECK(Deliver(linkA, again));
	poll(100U);
	VHAL_CHECK_EQ(CountSentTcp(linkA), sentA + 1U);
	VHAL_CHECK_EQ(CountSentTcp(linkB), sentB);
}


// The table of TcpTimeWait() has the 4 entries of the default: Tcp() alone builds it, and TcpTimeWait(255) is the largest that the builder takes.
static void TimeWaitTableSizes() {
	SimulatedLink defaultLink(macA);
	TcpInterfaceOne defaultHost(defaultLink);
	VHAL_CHECK_EQ(TcpIp::TcpMemoryTestAccess::TimeWaitEntries(defaultHost).size(), 4U);

	SimulatedLink maximumLink(macA);
	TimeWaitMaximum maximumHost(maximumLink);
	VHAL_CHECK_EQ(TcpIp::TcpMemoryTestAccess::TimeWaitEntries(maximumHost).size(), 255U);
}


// True when a used entry of the table holds the local port, with any remote end.
template <typename HostType>
static bool EntryHoldsPort(const HostType& host, uint16 localPort) {
	for (const TcpIp::TcpTimeWaitEntry& entry : TcpIp::TcpMemoryTestAccess::TimeWaitEntries(host)) {
		if (entry.used && entry.localPort == localPort) {
			return true;
		}
	}

	return false;
}


// The first free entry takes a new one, and a full table gives up the entry with the longest age (TcpTimeWaitTable::Insert). Three connections
// close at 1000, 2000 and 3000 ms into a table of two: the first two take the entries, and the third close replaces the older of them, the one
// that closed at 1000 ms. The second entry must stay, and so must the first one until the third close.
static void FullTableEvictsTheOldestOfTwoEntries() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TimeWaitTwoEntries host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	uint16 firstPort = 0U;
	uint32 firstSequence = 0U;
	uint32 peerNext = 0U;
	OpenAndCloseFirst(host, link, peerEndpoint, timeWaitPeerIsn, firstPort, firstSequence, peerNext);

	simulatedNowMs = 2000U;
	uint16 secondPort = 0U;
	uint32 secondSequence = 0U;
	TcpIp::TcpSocket second = OpenKnownPeer(host, link, peerEndpoint, 30000U, secondPort, secondSequence);
	VHAL_CHECK(second.IsValid());
	VHAL_CHECK_EQ(host.CloseTcp(second), ResultStatus::ok);
	VHAL_CHECK(Deliver(link, PeerAck(peerEndpoint, secondPort, 30001U, secondSequence + 2U)));
	host.Poll();
	VHAL_CHECK(EntryHoldsPort(host, firstPort));
	VHAL_CHECK(EntryHoldsPort(host, secondPort));

	simulatedNowMs = 3000U;
	uint16 thirdPort = 0U;
	uint32 thirdSequence = 0U;
	TcpIp::TcpSocket third = OpenKnownPeer(host, link, peerEndpoint, 40000U, thirdPort, thirdSequence);
	VHAL_CHECK(third.IsValid());
	VHAL_CHECK_EQ(host.CloseTcp(third), ResultStatus::ok);
	VHAL_CHECK(Deliver(link, PeerAck(peerEndpoint, thirdPort, 40001U, thirdSequence + 2U)));
	host.Poll();
	VHAL_CHECK(!EntryHoldsPort(host, firstPort));
	VHAL_CHECK(EntryHoldsPort(host, secondPort));
	VHAL_CHECK(EntryHoldsPort(host, thirdPort));
}


// RFC 9293 section 3.10.7.4 and RFC 5961 section 3: an entry whose window is closed (RCV.NXT at the edge) accepts only its exact RCV.NXT. The
// window closes this way: we half-close, and the peer's 2047 bytes and its FIN fill the 2048-byte window, so RCV.NXT lies at the edge. The FIN
// stops the window update, so the application's read does not open it. Released, the connection enters the table with the closed window. A RST
// outside the window is then dropped, with no answer, and the RST at RCV.NXT removes the entry.
static void ClosedWindowEntryAcceptsOnlyTheExactSequence() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TimeWaitOne host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	uint16 localPort = 0U;
	uint32 localSequence = 0U;
	TcpIp::TcpSocket socket = OpenScripted(host, link, peerEndpoint, macB, timeWaitPeerIsn, 4096U, 1460U, TcpIp::TcpSocketSettings{}, localPort, localSequence);
	VHAL_CHECK(socket.IsValid());
	VHAL_CHECK_EQ(host.ShutdownTcp(socket), ResultStatus::ok);
	VHAL_CHECK(Deliver(link, PeerAck(peerEndpoint, localPort, timeWaitPeerIsn + 1U, localSequence + 2U)));
	host.Poll();

	std::array<uint8, 1400U> firstText{};
	firstText.fill(static_cast<uint8>('x'));
	TcpIp::TcpSegment first = MakeSegment(peerPort, localPort, timeWaitPeerIsn + 1U, localSequence + 2U, tcpAck, 4096U);
	first.data = std::span<const uint8>(firstText);
	VHAL_CHECK(Deliver(link, PeerSegment(macB, macA, addressB, addressA, first, 0x0500U)));
	host.Poll();
	std::array<uint8, 647U> lastText{};
	lastText.fill(static_cast<uint8>('y'));
	TcpIp::TcpSegment last = MakeSegment(peerPort, localPort, timeWaitPeerIsn + 1U + 1400U, localSequence + 2U, static_cast<uint8>(tcpAck | tcpFin), 4096U);
	last.data = std::span<const uint8>(lastText);
	VHAL_CHECK(Deliver(link, PeerSegment(macB, macA, addressB, addressA, last, 0x0500U)));
	host.Poll();
	std::array<uint8, 2048U> buffer{};
	Result<uint32> read = host.ReceiveTcp(socket, buffer);
	VHAL_CHECK_EQ(read.Value(), 2047U);
	host.Poll();
	VHAL_CHECK_EQ(host.CloseTcp(socket), ResultStatus::ok);
	host.Poll();
	VHAL_CHECK_EQ(ConnectWithPort(host, localPort, peerEndpoint), ResultStatus::addressAlreadyInUse);

	uint32 nextExpected = timeWaitPeerIsn + 2049U;
	std::size_t before = link.SentCount();
	VHAL_CHECK(Deliver(link, PeerFrame(peerEndpoint, macB, macA, addressA, localPort, nextExpected + 1000U, localSequence + 2U, tcpRst, 4096U)));
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), before);
	VHAL_CHECK_EQ(ConnectWithPort(host, localPort, peerEndpoint), ResultStatus::addressAlreadyInUse);

	VHAL_CHECK(Deliver(link, PeerFrame(peerEndpoint, macB, macA, addressA, localPort, nextExpected, localSequence + 2U, tcpRst, 4096U)));
	host.Poll();
	VHAL_CHECK_EQ(ConnectWithPort(host, localPort, peerEndpoint), ResultStatus::ok);
}


// A SYN does not reopen a released connection in FIN-WAIT-2 (HandleTimeWait, step 2): its entry waits for the peer's FIN, so a SYN of the peer
// with a new sequence number is checked as any other segment. It is outside the window, so it gets the ACK, and no SYN,ACK goes out.
static void SynDoesNotReopenAReleasedFinWait2() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TimeWaitServer host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	uint16 localPort = 0U;
	uint32 localSequence = 0U;
	uint32 peerNext = 0U;
	OpenAndCloseFirst(host, link, peerEndpoint, timeWaitPeerIsn, localPort, localSequence, peerNext);
	VHAL_CHECK(host.ListenTcp(localPort).IsOk());

	std::size_t before = link.SentCount();
	VHAL_CHECK(Deliver(link, PeerFrame(peerEndpoint, macB, macA, addressA, localPort, 100000U, 0U, tcpSyn, 4096U)));
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), before + 1U);
	std::size_t reply = LastSentTcpIndex(link);
	VHAL_CHECK_EQ(SentFlags(link, reply), tcpAck);
	VHAL_CHECK_EQ(SentAcknowledgment(link, reply), peerNext);
}


// ListenTcp takes the ephemeral port of a TIME-WAIT entry that has passed its time: the choice of the port expires the entries first
// (ExpireTimeWait), although no poll has run since the time passed. The entry was made by a connection on port 49152, which is the first
// port that the choice of a listener tries.
static void ListenerTakesThePortOfAnExpiredEntry() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TimeWaitServer host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	TcpIp::TcpSocketSettings settings;
	settings.localPort = 49152U;
	uint16 localPort = 0U;
	uint32 localSequence = 0U;
	TcpIp::TcpSocket socket = OpenScripted(host, link, peerEndpoint, macB, timeWaitPeerIsn, 4096U, 1460U, settings, localPort, localSequence);
	VHAL_CHECK(socket.IsValid());
	VHAL_CHECK_EQ(localPort, 49152U);
	VHAL_CHECK_EQ(host.CloseTcp(socket), ResultStatus::ok);
	VHAL_CHECK(Deliver(link, PeerAck(peerEndpoint, localPort, timeWaitPeerIsn + 1U, localSequence + 2U)));
	host.Poll();

	simulatedNowMs = 1000U + 60000U;
	Result<TcpIp::TcpListener> listener = host.ListenTcp(0U);
	VHAL_CHECK(listener.IsOk());
	Result<uint16> chosen = host.LocalPortOf(listener.Value());
	VHAL_CHECK(chosen.IsOk());
	VHAL_CHECK_EQ(chosen.Value(), 49152U);
}


// The entry of a connection that the peer's FIN put into TIME-WAIT starts its time at the FIN, not at the ACK of that FIN, when the ACK went out
// late: the link refused it, and the entry is made once it has gone (SettleTimeWait takes WaitStartMs). The port is free 2 MSL after the FIN.
static void TimeWaitTimeStartsAtTheFinWhenItsAckWaitsForTheLink() {
	simulatedNowMs = 1000U;
	SimulatedLink wire(macB);
	SimulatedLink link(macA);
	SimulatedLink::Connect(link, wire);
	TimeWaitOne host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	uint16 localPort = 0U;
	uint32 localSequence = 0U;
	TcpIp::TcpSocket socket = OpenScripted(host, link, peerEndpoint, macB, timeWaitPeerIsn, 4096U, 1460U, TcpIp::TcpSocketSettings{}, localPort, localSequence);
	VHAL_CHECK(socket.IsValid());
	static_cast<void>(DrainWire(wire));
	VHAL_CHECK_EQ(host.ShutdownTcp(socket), ResultStatus::ok);
	host.Poll();
	static_cast<void>(DrainWire(wire));
	VHAL_CHECK(Deliver(link, PeerAck(peerEndpoint, localPort, timeWaitPeerIsn + 1U, localSequence + 2U)));
	host.Poll();

	std::array<uint8, 60> filler{};
	for (std::size_t index = 0U; index < SimulatedLink::queueDepth; index++) {
		VHAL_CHECK(wire.Inject(filler) == ResultStatus::ok);
	}

	uint32 finTime = 2000U;
	simulatedNowMs = finTime;
	VHAL_CHECK(Deliver(link, PeerFrame(peerEndpoint, macB, macA, addressA, localPort, timeWaitPeerIsn + 1U, localSequence + 2U, static_cast<uint8>(tcpFin | tcpAck), 4096U)));
	host.Poll();
	VHAL_CHECK_EQ(host.CloseTcp(socket), ResultStatus::ok);

	simulatedNowMs = finTime + 50000U;
	static_cast<void>(DrainWire(wire));
	host.Poll();
	static_cast<void>(DrainWire(wire));

	simulatedNowMs = finTime + 60000U;
	VHAL_CHECK_EQ(ConnectWithPort(host, localPort, peerEndpoint), ResultStatus::ok);
}


int main() {
	TimeWaitTimeStartsAtTheFinWhenItsAckWaitsForTheLink();
	SynDoesNotReopenAReleasedFinWait2();
	ListenerTakesThePortOfAnExpiredEntry();
	TimeWaitTableSizes();
	FullTableEvictsTheOldestOfTwoEntries();
	ClosedWindowEntryAcceptsOnlyTheExactSequence();
	SlotIsFreeAtOnceAfterOurClose();
	LastAckIsSentBeforeTheSlotMoves();
	FinWait2ReleasedTakesThePeerFin();
	FinWait2ReleasedTakesTheFinBehindOldText();
	FinWait2ReleasedResetsPeerText();
	TimeWaitResetWithExactSequenceRemoves();
	TimeWaitAnswersWithAckAndNeverAnswersAnAck();
	FullTableReplacesTheOldestEntry();
	ReopenedSynTakesTheClockNumberAfterOldSendNext();
	ReopenedSynAtTheSameClockGetsTheFloor();
	ReopeningSynWithoutRoomIsDropped();
	SynWithoutListenerIsAnsweredWithAck();
	EntryExpiresAcrossTheWrapOfTheClock();
	EphemeralSearchSkipsTheEntries();
	AddressChangeEmptiesTheEntries();
	FiftyClientsOneAfterAnotherOnOnePort();
	FinAgainGetsItsAckAndNoMoreTime();
	EntryAnswersInTheOrderOfTheChecksBeforeTheFin();
	EntryAnswersInTheOrderOfTheChecksInTimeWait();
	LostAckOfLastTextAfterOurCloseIsAnsweredFromTheTable();
	TwoEntriesOfOneConnectionDoNotAnswerEachOther();
	return VhalCheck::Finish("TestInterfaceTcpTimeWait");
}
