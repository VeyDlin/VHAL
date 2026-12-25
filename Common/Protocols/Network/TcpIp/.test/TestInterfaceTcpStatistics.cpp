#include "TcpInterfaceTestSupport.h"
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/TcpSocket.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <array>
#include <cstddef>
#include <cstdio>


// The counters of the TCP segments of the interface. segmentsSent counts each TCP segment that the module gives to IPv4 and that IPv4 takes,
// the resets included: the answer to a segment with no connection, the RST of AbortTcp() and the RST of a connection's output. resetsSent
// counts those of them that are resets. A segment that waits for an ARP reply counts as sent. Where no segment waits and the link takes every
// one, segmentsSent equals the TCP frames on the wire.
//
// The connections counters count each connection once: connectionsOpened at the active open, connectionsFailed when a connection's error goes
// from ok to another status, in the call that makes the change. A connection that has failed, and is not closed yet, is not counted again.
using namespace InterfaceTest;


// A segment of the peer to our connection, with its text. The text is kept by the caller until the frame is delivered.
static TestFrame PeerData(uint16 destinationPort, uint32 sequence, uint32 acknowledgment, uint8 flags, uint16 window, std::span<const uint8> data) {
	TcpIp::TcpSegment segment = MakeSegment(peerPort, destinationPort, sequence, acknowledgment, flags, window);
	segment.data = data;
	return PeerSegment(macB, macA, addressB, addressA, segment, 0x0500U);
}


// The answer to a segment for no connection is a reset, and the link takes it as a TCP frame. It is counted in resetsSent and in segmentsSent.
static void ResetAnswerIsCountedAsSegment() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceStatistics host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	TcpIp::TcpSegment segment = MakeSegment(80U, 9999U, 5000U, 0U, tcpSyn, 1024U);
	TestFrame frame = PeerSegment(macB, macA, addressB, addressA, segment, 7U);
	VHAL_CHECK(Deliver(link, frame));
	host.Poll();
	TcpIp::TcpStatistics statistics = host.GetTcpStatistics();
	VHAL_CHECK_EQ(statistics.resetsSent, 1U);
	VHAL_CHECK_EQ(statistics.segmentsSent, 1U);
	VHAL_CHECK_EQ(statistics.segmentsSent, static_cast<uint32>(CountSentTcp(link)));
}


// The RST of AbortTcp() is a segment that the module gave to IPv4: segmentsSent counts it with resetsSent.
static void AbortResetIsCountedAsSegment() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceStatistics host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	uint16 localPort = 0U;
	uint32 localSequence = 0U;
	TcpIp::TcpSocket socket = OpenScripted(host, link, Endpoint{ addressB, peerPort }, macB, 20480U, 65535U, 0U, TcpIp::TcpSocketSettings{}, localPort, localSequence);
	TcpIp::TcpStatistics before = host.GetTcpStatistics();
	VHAL_CHECK_EQ(host.AbortTcp(socket), ResultStatus::ok);
	TcpIp::TcpStatistics statistics = host.GetTcpStatistics();
	VHAL_CHECK_EQ(statistics.resetsSent, before.resetsSent + 1U);
	VHAL_CHECK_EQ(statistics.segmentsSent, before.segmentsSent + 1U);
	VHAL_CHECK_EQ(statistics.segmentsSent, static_cast<uint32>(CountSentTcp(link)));
}


// The RST that CloseTcp() leaves for unread bytes goes out in the output of the connection: it is counted in both counters as well.
static void OutputResetIsCountedAsSegment() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceStatistics host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	uint16 localPort = 0U;
	uint32 localSequence = 0U;
	TcpIp::TcpSocket socket = OpenScripted(host, link, Endpoint{ addressB, peerPort }, macB, 20480U, 65535U, 0U, TcpIp::TcpSocketSettings{}, localPort, localSequence);
	std::array<uint8, 5> five{ 'h', 'e', 'l', 'l', 'o' };
	VHAL_CHECK(Deliver(link, PeerData(localPort, 20481U, localSequence, tcpAck, 65535U, five)));
	host.Poll();
	TcpIp::TcpStatistics before = host.GetTcpStatistics();
	VHAL_CHECK_EQ(host.CloseTcp(socket), ResultStatus::ok);
	TcpIp::TcpStatistics statistics = host.GetTcpStatistics();
	VHAL_CHECK_EQ(statistics.resetsSent, before.resetsSent + 1U);
	VHAL_CHECK_EQ(statistics.segmentsSent, before.segmentsSent + 1U);
	VHAL_CHECK_EQ(statistics.segmentsSent, static_cast<uint32>(CountSentTcp(link)));
}


// A SYN to a host whose MAC is not known waits for the ARP reply: the link has seen only the ARP request, and no TCP frame. The SYN counts as
// sent, since the module gave it to IPv4 and IPv4 took it into the pending table.
static void SegmentWaitingForArpCountsAsSent() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceStatistics host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	Result<TcpIp::TcpSocket> handle = host.ConnectTcp(Endpoint{ addressB, peerPort }, TcpIp::TcpSocketSettings{});
	VHAL_CHECK(handle.IsOk());
	TcpIp::TcpStatistics statistics = host.GetTcpStatistics();
	VHAL_CHECK_EQ(statistics.segmentsSent, 1U);
	VHAL_CHECK_EQ(statistics.resetsSent, 0U);
	VHAL_CHECK_EQ(CountSentTcp(link), 0U);
}


// One connection through every kind of event, and each counter exact at the end. The handshake sends the SYN and the ACK and receives the
// SYN,ACK. Five bytes go each way: the application's bytes carry the acknowledgment, and the peer's bytes are acknowledged after the delayed
// ACK time of 200 ms. Then one segment is retransmitted after the 1000 ms time-out. A segment with a bad checksum is dropped. A SYN to a closed
// port is answered with a reset, and the peer's reset ends the connection with connectionReset. Expected: segmentsSent 7 (SYN, ACK, five bytes,
// the delayed ACK, three bytes, their retransmission, the reset), segmentsReceived 6 (the SYN,ACK, two ACKs, the peer's five bytes, the SYN and
// the RST), segmentsRetransmitted 1, segmentsDroppedBadChecksum 1, resetsSent 1, resetsReceived 1, connectionsOpened 1, connectionsFailed 1.
static void ScriptedLifeCountsEachCounterOnce() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceStatistics host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	uint16 localPort = 0U;
	uint32 localSequence = 0U;
	TcpIp::TcpSocket socket = OpenScripted(host, link, Endpoint{ addressB, peerPort }, macB, 20480U, 65535U, 0U, TcpIp::TcpSocketSettings{}, localPort, localSequence);
	VHAL_CHECK(socket.IsValid());
	TcpIp::TcpStatistics statistics = host.GetTcpStatistics();
	VHAL_CHECK_EQ(statistics.connectionsOpened, 1U);
	VHAL_CHECK_EQ(statistics.segmentsSent, 2U);
	VHAL_CHECK_EQ(statistics.segmentsReceived, 1U);

	std::array<uint8, 5> world{ 'w', 'o', 'r', 'l', 'd' };
	Result<uint32> sent = host.SendTcp(socket, world);
	VHAL_CHECK_EQ(sent.Value(), 5U);
	VHAL_CHECK(Deliver(link, PeerData(localPort, 20481U, localSequence + 6U, tcpAck, 65535U, std::span<const uint8>())));
	host.Poll();

	std::array<uint8, 5> hello{ 'h', 'e', 'l', 'l', 'o' };
	VHAL_CHECK(Deliver(link, PeerData(localPort, 20481U, localSequence + 6U, static_cast<uint8>(tcpAck | tcpPsh), 65535U, hello)));
	host.Poll();
	simulatedNowMs = 1200U;
	host.Poll();

	std::array<uint8, 3> abc{ 'a', 'b', 'c' };
	VHAL_CHECK_EQ(host.SendTcp(socket, abc).Value(), 3U);
	simulatedNowMs = 2199U;
	host.Poll();
	simulatedNowMs = 2200U;
	host.Poll();
	VHAL_CHECK(Deliver(link, PeerData(localPort, 20486U, localSequence + 9U, tcpAck, 65535U, std::span<const uint8>())));
	host.Poll();

	std::array<uint8, 1> stray{ 'x' };
	TestFrame corrupt = PeerData(localPort, 20486U, localSequence + 9U, tcpAck, 65535U, stray);
	corrupt.bytes[54] = static_cast<uint8>(corrupt.bytes[54] ^ 0x01U);
	VHAL_CHECK(Deliver(link, corrupt));
	host.Poll();

	TcpIp::TcpSegment syn = MakeSegment(peerPort, 9999U, 5000U, 0U, tcpSyn, 1024U);
	VHAL_CHECK(Deliver(link, PeerSegment(macB, macA, addressB, addressA, syn, 0x0600U)));
	host.Poll();

	VHAL_CHECK(Deliver(link, PeerData(localPort, 20486U, 0U, tcpRst, 0U, std::span<const uint8>())));
	host.Poll();

	statistics = host.GetTcpStatistics();
	VHAL_CHECK_EQ(statistics.connectionsOpened, 1U);
	VHAL_CHECK_EQ(statistics.connectionsFailed, 1U);
	VHAL_CHECK_EQ(statistics.segmentsSent, 7U);
	VHAL_CHECK_EQ(statistics.segmentsSent, static_cast<uint32>(CountSentTcp(link)));
	VHAL_CHECK_EQ(statistics.segmentsReceived, 6U);
	VHAL_CHECK_EQ(statistics.segmentsRetransmitted, 1U);
	VHAL_CHECK_EQ(statistics.segmentsDroppedBadChecksum, 1U);
	VHAL_CHECK_EQ(statistics.resetsSent, 1U);
	VHAL_CHECK_EQ(statistics.resetsReceived, 1U);

	host.ClearAddress();
	TcpIp::TcpStatistics afterClear = host.GetTcpStatistics();
	VHAL_CHECK_EQ(afterClear.connectionsFailed, 1U);
}


// A connection that is open when ClearAddress() runs fails with networkDroppedConnection, and that failure is counted once. A second
// ClearAddress() finds the connection closed and counts nothing.
static void ClearAddressFailureCountsOnce() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceStatistics host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	uint16 localPort = 0U;
	uint32 localSequence = 0U;
	TcpIp::TcpSocket socket = OpenScripted(host, link, Endpoint{ addressB, peerPort }, macB, 20480U, 65535U, 0U, TcpIp::TcpSocketSettings{}, localPort, localSequence);
	VHAL_CHECK_EQ(host.GetTcpStatistics().connectionsFailed, 0U);
	host.ClearAddress();
	VHAL_CHECK_EQ(host.GetTcpStatistics().connectionsFailed, 1U);
	Result<TcpIp::TcpStatus> status = host.StatusOf(socket);
	VHAL_CHECK(status.IsOk());
	VHAL_CHECK(status.Value().error == ResultStatus::networkDroppedConnection);
	host.ClearAddress();
	VHAL_CHECK_EQ(host.GetTcpStatistics().connectionsFailed, 1U);
}


// A connection whose SYN is never answered fails with connectionTimedOut when its connect timeout runs out, and that is counted once. The Poll
// after the failure, while the handle is still held, does not count it again.
static void TimeoutFailureCountsOnce() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceStatistics host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	TcpIp::TcpSocketSettings settings;
	settings.connectTimeoutMs = 3000U;
	Result<TcpIp::TcpSocket> handle = host.ConnectTcp(Endpoint{ addressB, peerPort }, settings);
	VHAL_CHECK(handle.IsOk());
	static_cast<void>(link.Inject(ArpReplyFrame(macB, addressB, macA, addressA)));
	host.Poll();
	simulatedNowMs = 3999U;
	host.Poll();
	VHAL_CHECK_EQ(host.GetTcpStatistics().connectionsFailed, 0U);
	simulatedNowMs = 4000U;
	host.Poll();
	VHAL_CHECK_EQ(host.GetTcpStatistics().connectionsFailed, 1U);
	Result<TcpIp::TcpStatus> status = host.StatusOf(handle.Value());
	VHAL_CHECK(status.Value().error == ResultStatus::connectionTimedOut);
	simulatedNowMs = 5000U;
	host.Poll();
	VHAL_CHECK_EQ(host.GetTcpStatistics().connectionsFailed, 1U);
}


// A port unreachable that quotes the SYN of a connection in SYN-SENT refuses it: connectionRefused, counted once. A second copy of the same error
// finds the connection closed and counts nothing.
static void IcmpRefusalCountsOnce() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceStatistics host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	Result<TcpIp::TcpSocket> handle = host.ConnectTcp(Endpoint{ addressB, peerPort }, TcpIp::TcpSocketSettings{});
	VHAL_CHECK(handle.IsOk());
	static_cast<void>(link.Inject(ArpReplyFrame(macB, addressB, macA, addressA)));
	host.Poll();
	VHAL_CHECK_EQ(CountSentTcp(link), 1U);
	std::size_t syn = 0U;
	while (syn < link.SentCount() && !(SentIsTcp(link, syn) && SentFlags(link, syn) == tcpSyn)) {
		syn++;
	}

	VHAL_CHECK(syn < link.SentCount());
	uint16 localPort = SentSourcePort(link, syn);
	uint32 localSequence = SentSequence(link, syn);

	TestFrame refusal = IcmpUnreachable(addressB, macB, macA, addressA, TcpIp::IcmpPacket::codePortUnreachable, 0U, addressA, addressB, localPort, peerPort, localSequence);
	VHAL_CHECK(Deliver(link, refusal));
	host.Poll();
	VHAL_CHECK_EQ(host.GetTcpStatistics().connectionsFailed, 1U);
	Result<TcpIp::TcpStatus> status = host.StatusOf(handle.Value());
	VHAL_CHECK(status.Value().error == ResultStatus::connectionRefused);

	VHAL_CHECK(Deliver(link, refusal));
	host.Poll();
	VHAL_CHECK_EQ(host.GetTcpStatistics().connectionsFailed, 1U);
}


// A TCP segment whose data offset is below 5 words is malformed: it is counted in framesMalformed of the interface, not as a bad checksum.
static void MalformedSegmentIsCountedAsMalformedFrame() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceStatistics host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	TcpIp::TcpSegment segment = MakeSegment(peerPort, 9999U, 5000U, 0U, tcpSyn, 1024U);
	TestFrame frame = PeerSegment(macB, macA, addressB, addressA, segment, 9U);
	frame.bytes[46] = 0x40U;
	VHAL_CHECK(Deliver(link, frame));
	host.Poll();
	VHAL_CHECK_EQ(host.GetStatistics().framesMalformed, 1U);
	VHAL_CHECK_EQ(host.GetStatistics().framesBadChecksum, 0U);
	VHAL_CHECK_EQ(host.GetTcpStatistics().segmentsDroppedBadChecksum, 0U);
	VHAL_CHECK_EQ(host.GetTcpStatistics().segmentsReceived, 0U);
}


// A reset that the link refuses is not counted: AbortTcp() with the link down sends nothing, so resetsSent and segmentsSent stay as they were.
static void RefusedAbortResetIsNotCounted() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceStatistics host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	uint16 localPort = 0U;
	uint32 localSequence = 0U;
	TcpIp::TcpSocket socket = OpenScripted(host, link, Endpoint{ addressB, peerPort }, macB, 20480U, 65535U, 0U, TcpIp::TcpSocketSettings{}, localPort, localSequence);
	TcpIp::TcpStatistics before = host.GetTcpStatistics();
	link.SetUp(false);
	VHAL_CHECK_EQ(host.AbortTcp(socket), ResultStatus::ok);
	TcpIp::TcpStatistics statistics = host.GetTcpStatistics();
	VHAL_CHECK_EQ(statistics.resetsSent, before.resetsSent);
	VHAL_CHECK_EQ(statistics.segmentsSent, before.segmentsSent);
}


// A connection that a peer's RST has failed is counted once, also when a later segment of the peer arrives for it while the handle is still held:
// the arrival finds the connection closed, and the failure is not new (CountTcpFailure in HandleTcp).
static void ArrivalAtAFailedConnectionCountsNothing() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceStatistics host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	uint16 localPort = 0U;
	uint32 localSequence = 0U;
	TcpIp::TcpSocket socket = OpenScripted(host, link, Endpoint{ addressB, peerPort }, macB, 20480U, 65535U, 0U, TcpIp::TcpSocketSettings{}, localPort, localSequence);
	VHAL_CHECK(socket.IsValid());

	VHAL_CHECK(Deliver(link, PeerFrame(Endpoint{ addressB, peerPort }, macB, macA, addressA, localPort, 20481U, 0U, tcpRst, 0U)));
	host.Poll();
	VHAL_CHECK_EQ(host.GetTcpStatistics().connectionsFailed, 1U);

	VHAL_CHECK(Deliver(link, PeerFrame(Endpoint{ addressB, peerPort }, macB, macA, addressA, localPort, 20481U, localSequence + 1U, tcpAck, 4096U)));
	host.Poll();
	VHAL_CHECK_EQ(host.GetTcpStatistics().connectionsFailed, 1U);
	Result<TcpIp::TcpStatus> status = host.StatusOf(socket);
	VHAL_CHECK(status.IsOk());
	VHAL_CHECK(status.Value().error == ResultStatus::connectionReset);
}


int main() {
	ArrivalAtAFailedConnectionCountsNothing();
	ResetAnswerIsCountedAsSegment();
	AbortResetIsCountedAsSegment();
	OutputResetIsCountedAsSegment();
	SegmentWaitingForArpCountsAsSent();
	ScriptedLifeCountsEachCounterOnce();
	ClearAddressFailureCountsOnce();
	TimeoutFailureCountsOnce();
	IcmpRefusalCountsOnce();
	MalformedSegmentIsCountedAsMalformedFrame();
	RefusedAbortResetIsNotCounted();
	return VhalCheck::Finish("TestInterfaceTcpStatistics");
}
