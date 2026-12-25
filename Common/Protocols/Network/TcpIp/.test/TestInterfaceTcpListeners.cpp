#include "TcpInterfaceTestSupport.h"
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/TcpSegment.h>
#include <Protocols/Network/TcpIp/TcpSocket.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <span>


// The listeners of the TCP module over the simulated wire. The peers are scripted: a SYN of a peer is a frame built with the codecs, with the
// peer's initial sequence number (1000, 2000, ...), and the host's SYN,ACK acknowledges that number plus one. The test reads the host's initial
// sequence number from the SYN,ACK it sent, and builds the peer's ACK from it. The last test pairs a server and a client of two interfaces.
using namespace InterfaceTest;


inline constexpr uint16 listenPort = 80U;
inline constexpr uint16 otherListenPort = 81U;
inline constexpr Endpoint peerFirst{ addressB, 40000U };
inline constexpr Endpoint peerSecond{ addressB, 40001U };
inline constexpr Endpoint peerThird{ addressB, 40002U };
inline constexpr Endpoint peerFourth{ addressB, 40003U };
inline constexpr Ipv4Address newAddress(192, 168, 1, 20);
inline constexpr std::size_t transferBytes = 102400U;


// The error of a result, or ok when it has a value. A test compares the status with what it expects.
template <typename Value>
static ResultStatus ErrorOf(const Result<Value>& result) {
	return result.IsErr() ? result.Error() : ResultStatus::ok;
}


// A SYN of a peer to a port of the host, with the given sequence number, the window of 4000 and the MSS option of 1460 bytes.
static TestFrame SynFrom(Endpoint peer, uint32 sequence, Ipv4Address hostAddress, uint16 hostPort) {
	TcpIp::TcpSegment syn = MakeSegment(peer.port, hostPort, sequence, 0U, tcpSyn, 4000U);
	syn.maximumSegmentSize = 1460U;
	return PeerSegment(macB, macA, peer.address, hostAddress, syn, 0x0400U);
}


// True when the log holds a SYN,ACK with the given acknowledgment number.
static bool SentSynAckTo(const SimulatedLink& link, uint32 acknowledgment) {
	std::size_t total = link.SentCount();
	std::size_t first = total > SimulatedLink::logDepth ? total - SimulatedLink::logDepth : 0U;
	for (std::size_t index = first; index < total; index++) {
		if (SentIsTcp(link, index) && SentFlags(link, index) == static_cast<uint8>(tcpSyn | tcpAck) && SentAcknowledgment(link, index) == acknowledgment) {
			return true;
		}
	}

	return false;
}


// The initial sequence number of the SYN,ACK that the log holds for the given acknowledgment number, or 0 when there is none.
static uint32 SynAckSequenceTo(const SimulatedLink& link, uint32 acknowledgment) {
	std::size_t total = link.SentCount();
	std::size_t first = total > SimulatedLink::logDepth ? total - SimulatedLink::logDepth : 0U;
	for (std::size_t index = total; index > first; index--) {
		if (SentIsTcp(link, index - 1U) && SentFlags(link, index - 1U) == static_cast<uint8>(tcpSyn | tcpAck) && SentAcknowledgment(link, index - 1U) == acknowledgment) {
			return SentSequence(link, index - 1U);
		}
	}

	return 0U;
}


// The ACK of a peer that completes the handshake of its SYN, which the host answered with the SYN,ACK whose sequence number is isn.
static TestFrame AckOf(Endpoint peer, uint16 hostPort, uint32 peerNext, uint32 isn, Ipv4Address hostAddress) {
	return PeerFrame(peer, macB, macA, hostAddress, hostPort, peerNext, isn + 1U, tcpAck, 4000U);
}


// The SYN,ACK of the first peer is answered by an ACK, so the connection is established and waits for the application.
static void EstablishPending(TcpInterfaceListeners& host, SimulatedLink& link, Endpoint peer, uint32 peerSequence) {
	VHAL_CHECK(Deliver(link, AckOf(peer, listenPort, peerSequence + 1U, SynAckSequenceTo(link, peerSequence + 1U), addressA)));
	host.Poll();
}


// A passive open with its frames compared to the RFC: ports, flags, acknowledgment, window and the MSS option of the SYN,ACK, then the
// connection is handed out by AcceptTcp once the peer's ACK arrives.
static void PassiveOpenFrames() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceOneListener host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	Result<TcpIp::TcpListener> listener = host.ListenTcp(listenPort);
	VHAL_CHECK(listener.IsOk());
	LearnPeer(host, link, peerFirst, macB);

	VHAL_CHECK(Deliver(link, SynFrom(peerFirst, 1000U, addressA, listenPort)));
	host.Poll();
	std::size_t synAck = LastSentTcpIndex(link);
	VHAL_CHECK(synAck < link.SentCount());
	VHAL_CHECK_EQ(SentSourcePort(link, synAck), listenPort);
	VHAL_CHECK_EQ(SentDestinationPort(link, synAck), peerFirst.port);
	VHAL_CHECK_EQ(SentFlags(link, synAck), static_cast<uint8>(tcpSyn | tcpAck));
	VHAL_CHECK_EQ(SentAcknowledgment(link, synAck), 1001U);
	VHAL_CHECK_EQ(SentWindow(link, synAck), 2048U);

	// The MSS option (RFC 9293 section 3.2) is kind 2, length 4 and the announced 1460 bytes, after the 20-byte TCP header: data offset 6.
	std::span<const uint8> frame = link.SentFrame(synAck);
	VHAL_CHECK_EQ(frame[46] >> 4U, 6U);
	VHAL_CHECK_EQ(frame[54], 2U);
	VHAL_CHECK_EQ(frame[55], 4U);
	VHAL_CHECK_EQ(ReadBe16(frame, 56), 1460U);

	VHAL_CHECK(Deliver(link, AckOf(peerFirst, listenPort, 1001U, SentSequence(link, synAck), addressA)));
	host.Poll();
	Result<TcpIp::TcpSocket> accepted = host.AcceptTcp(listener.Value());
	VHAL_CHECK(accepted.IsOk());
	Result<TcpIp::TcpStatus> status = host.StatusOf(accepted.Value());
	VHAL_CHECK(status.IsOk());
	VHAL_CHECK(status.Value().state == TcpIp::TcpState::established);
	VHAL_CHECK(status.Value().peer == peerFirst);
	VHAL_CHECK_EQ(status.Value().localPort, listenPort);
}


// ListenTcp and AcceptTcp work before the interface has an address. After the address is set, a closed listener and its handle give notExist.
static void ListenAndAcceptWithoutAddress() {
	SimulatedLink link(macA);
	TcpInterfaceOneListener host(link);
	Result<TcpIp::TcpListener> listener = host.ListenTcp(listenPort);
	VHAL_CHECK(listener.IsOk());
	VHAL_CHECK_EQ(ErrorOf(host.AcceptTcp(listener.Value())), ResultStatus::timeout);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	VHAL_CHECK_EQ(ErrorOf(host.AcceptTcp(listener.Value())), ResultStatus::timeout);
	VHAL_CHECK_EQ(host.LocalPortOf(listener.Value()).Value(), listenPort);
	VHAL_CHECK_EQ(host.CloseTcpListener(listener.Value()), ResultStatus::ok);
	VHAL_CHECK_EQ(host.CloseTcpListener(listener.Value()), ResultStatus::notExist);
	VHAL_CHECK_EQ(ErrorOf(host.AcceptTcp(listener.Value())), ResultStatus::notExist);
	VHAL_CHECK_EQ(ErrorOf(host.LocalPortOf(listener.Value())), ResultStatus::notExist);
}


// The refusals of ListenTcp in their order: the parameters first, then a port that a listener holds, then a full table.
static void ListenerRefusals() {
	SimulatedLink link(macA);
	TcpInterfaceOneListener host(link);
	VHAL_CHECK(host.ListenTcp(listenPort).IsOk());

	TcpIp::TcpListenerSettings noBacklog;
	noBacklog.backlog = 0U;
	VHAL_CHECK_EQ(ErrorOf(host.ListenTcp(otherListenPort, noBacklog)), ResultStatus::invalidParameter);

	TcpIp::TcpListenerSettings noHandshake;
	noHandshake.handshakeTimeoutMs = 0U;
	VHAL_CHECK_EQ(ErrorOf(host.ListenTcp(otherListenPort, noHandshake)), ResultStatus::invalidParameter);

	TcpIp::TcpListenerSettings longHandshake;
	longHandshake.handshakeTimeoutMs = TcpIp::MaximumTcpIntervalMs + 1U;
	VHAL_CHECK_EQ(ErrorOf(host.ListenTcp(otherListenPort, longHandshake)), ResultStatus::invalidParameter);

	TcpIp::TcpListenerSettings longKeepAlive;
	longKeepAlive.keepAliveMs = TcpIp::MaximumTcpIntervalMs + 1U;
	VHAL_CHECK_EQ(ErrorOf(host.ListenTcp(otherListenPort, longKeepAlive)), ResultStatus::invalidParameter);

	VHAL_CHECK_EQ(ErrorOf(host.ListenTcp(listenPort)), ResultStatus::addressAlreadyInUse);
	VHAL_CHECK_EQ(ErrorOf(host.ListenTcp(otherListenPort)), ResultStatus::busy);
}


// Port 0 takes a free ephemeral port, and two listeners never share one.
static void EphemeralListenPorts() {
	SimulatedLink link(macA);
	TcpInterfaceListeners host(link);
	Result<TcpIp::TcpListener> first = host.ListenTcp(0U);
	Result<TcpIp::TcpListener> second = host.ListenTcp(0U);
	VHAL_CHECK(first.IsOk());
	VHAL_CHECK(second.IsOk());
	uint16 firstPort = host.LocalPortOf(first.Value()).Value();
	uint16 secondPort = host.LocalPortOf(second.Value()).Value();
	VHAL_CHECK(firstPort >= 49152U);
	VHAL_CHECK(secondPort >= 49152U);
	VHAL_CHECK(firstPort != secondPort);
	VHAL_CHECK_EQ(ErrorOf(host.ListenTcp(0U)), ResultStatus::busy);
}


// A SYN for a connection that exists goes to that connection: the peer's second SYN is answered by an ACK of the connection, and the second
// peer still finds room in the backlog of two. A third peer's SYN has no room and gets no answer.
static void ExistingConnectionFirst() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceListeners host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	VHAL_CHECK(host.ListenTcp(listenPort).IsOk());
	LearnPeer(host, link, peerFirst, macB);

	VHAL_CHECK(Deliver(link, SynFrom(peerFirst, 1000U, addressA, listenPort)));
	host.Poll();
	std::size_t firstAnswer = LastSentTcpIndex(link);

	VHAL_CHECK(Deliver(link, SynFrom(peerFirst, 1000U, addressA, listenPort)));
	host.Poll();
	std::size_t secondAnswer = LastSentTcpIndex(link);
	VHAL_CHECK(secondAnswer > firstAnswer);
	VHAL_CHECK_EQ(SentFlags(link, secondAnswer), tcpAck);
	VHAL_CHECK_EQ(SentAcknowledgment(link, secondAnswer), 1001U);

	VHAL_CHECK(Deliver(link, SynFrom(peerSecond, 2000U, addressA, listenPort)));
	host.Poll();
	VHAL_CHECK(SentSynAckTo(link, 2001U));

	VHAL_CHECK(Deliver(link, SynFrom(peerThird, 3000U, addressA, listenPort)));
	host.Poll();
	VHAL_CHECK(!SentSynAckTo(link, 3001U));
	VHAL_CHECK_EQ(host.GetTcpStatistics().connectionsDropped, 1U);
}


// A full backlog drops the SYN in silence, so the client tries again. The pending connection holds its place until the application accepts it,
// even when it is established, and then the client's next SYN is answered.
static void BacklogDropsSilently() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceListeners host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	Result<TcpIp::TcpListener> listener = host.ListenTcp(listenPort);
	VHAL_CHECK(listener.IsOk());
	LearnPeer(host, link, peerFirst, macB);

	VHAL_CHECK(Deliver(link, SynFrom(peerFirst, 1000U, addressA, listenPort)));
	VHAL_CHECK(Deliver(link, SynFrom(peerSecond, 2000U, addressA, listenPort)));
	host.Poll();
	VHAL_CHECK(SentSynAckTo(link, 1001U));
	VHAL_CHECK(SentSynAckTo(link, 2001U));

	std::size_t before = link.SentCount();
	VHAL_CHECK(Deliver(link, SynFrom(peerThird, 3000U, addressA, listenPort)));
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), before);
	VHAL_CHECK_EQ(host.GetTcpStatistics().connectionsDropped, 1U);

	EstablishPending(host, link, peerFirst, 1000U);
	VHAL_CHECK(Deliver(link, SynFrom(peerThird, 3000U, addressA, listenPort)));
	host.Poll();
	VHAL_CHECK(!SentSynAckTo(link, 3001U));

	VHAL_CHECK(host.AcceptTcp(listener.Value()).IsOk());
	VHAL_CHECK_EQ(host.GetTcpStatistics().connectionsAccepted, 1U);
	VHAL_CHECK(Deliver(link, SynFrom(peerThird, 3000U, addressA, listenPort)));
	host.Poll();
	VHAL_CHECK(SentSynAckTo(link, 3001U));
}


// A RST in SYN-RECEIVED ends a passive connection with no error, and its slot is free without a call of the application (RFC 9293 section
// 3.10.7.4). A RST outside the window is dropped and frees nothing. A half-open connection that gets no ACK ends after 10 seconds, and a SYN that
// comes after the end is answered.
static void ResetAndHandshakeTimeoutFreeSlots() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceListeners host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	VHAL_CHECK(host.ListenTcp(listenPort).IsOk());
	LearnPeer(host, link, peerFirst, macB);

	VHAL_CHECK(Deliver(link, SynFrom(peerFirst, 1000U, addressA, listenPort)));
	VHAL_CHECK(Deliver(link, SynFrom(peerSecond, 2000U, addressA, listenPort)));
	host.Poll();
	VHAL_CHECK(SentSynAckTo(link, 1001U));
	VHAL_CHECK(SentSynAckTo(link, 2001U));

	std::size_t before = link.SentCount();
	VHAL_CHECK(Deliver(link, PeerFrame(peerFirst, macB, macA, addressA, listenPort, 5000U, 0U, tcpRst, 4000U)));
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), before);

	VHAL_CHECK(Deliver(link, SynFrom(peerThird, 3000U, addressA, listenPort)));
	host.Poll();
	VHAL_CHECK(!SentSynAckTo(link, 3001U));
	VHAL_CHECK_EQ(link.SentCount(), before);

	VHAL_CHECK(Deliver(link, PeerFrame(peerFirst, macB, macA, addressA, listenPort, 1001U, 0U, tcpRst, 4000U)));
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), before);
	VHAL_CHECK_EQ(host.GetTcpStatistics().connectionsFailed, 0U);

	VHAL_CHECK(Deliver(link, SynFrom(peerThird, 3000U, addressA, listenPort)));
	host.Poll();
	VHAL_CHECK(SentSynAckTo(link, 3001U));

	simulatedNowMs += 9999U;
	host.Poll();
	VHAL_CHECK(Deliver(link, SynFrom(peerFourth, 4000U, addressA, listenPort)));
	host.Poll();
	VHAL_CHECK(!SentSynAckTo(link, 4001U));

	simulatedNowMs += 1U;
	host.Poll();
	VHAL_CHECK(Deliver(link, SynFrom(peerFourth, 4000U, addressA, listenPort)));
	host.Poll();
	VHAL_CHECK(SentSynAckTo(link, 4001U));
}


// An ICMP Destination Unreachable that quotes the SYN,ACK of a half-open connection acts on it when the sequence number is in flight, and is
// counted as ignored when it is not. The soft errors do not end the handshake, and the peer's ACK still establishes the connection.
static void IcmpQuotesSynAck() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceListeners host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	Result<TcpIp::TcpListener> listener = host.ListenTcp(listenPort);
	VHAL_CHECK(listener.IsOk());
	LearnPeer(host, link, peerFirst, macB);

	VHAL_CHECK(Deliver(link, SynFrom(peerFirst, 1000U, addressA, listenPort)));
	host.Poll();
	uint32 isn = SynAckSequenceTo(link, 1001U);
	VHAL_CHECK(isn != 0U);

	TestFrame inFlight = IcmpUnreachable(addressB, macB, macA, addressA, 0U, 0U, addressA, addressB, listenPort, peerFirst.port, isn);
	VHAL_CHECK(Deliver(link, inFlight));
	host.Poll();
	VHAL_CHECK_EQ(host.GetStatistics().icmpIgnored, 0U);

	TestFrame notInFlight = IcmpUnreachable(addressB, macB, macA, addressA, 0U, 0U, addressA, addressB, listenPort, peerFirst.port, isn + 5U);
	VHAL_CHECK(Deliver(link, notInFlight));
	host.Poll();
	VHAL_CHECK_EQ(host.GetStatistics().icmpIgnored, 1U);

	TestFrame portUnreachable = IcmpUnreachable(addressB, macB, macA, addressA, 3U, 0U, addressA, addressB, listenPort, peerFirst.port, isn);
	VHAL_CHECK(Deliver(link, portUnreachable));
	host.Poll();
	VHAL_CHECK_EQ(host.GetStatistics().icmpIgnored, 1U);

	EstablishPending(host, link, peerFirst, 1000U);
	VHAL_CHECK(host.AcceptTcp(listener.Value()).IsOk());
}


// CloseTcpListener resets the pending connection with a RST at its sequence number, and frees the port. The peer's last ACK then finds no
// connection, and the RST it draws comes from the reset rule of the closed port. A listener opened again on the same port takes no connection
// of the old one: it accepts nothing.
static void ListenerCloseAndReopen() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceListeners host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	Result<TcpIp::TcpListener> old = host.ListenTcp(listenPort);
	VHAL_CHECK(old.IsOk());
	LearnPeer(host, link, peerFirst, macB);

	VHAL_CHECK(Deliver(link, SynFrom(peerFirst, 1000U, addressA, listenPort)));
	host.Poll();
	uint32 isn = SynAckSequenceTo(link, 1001U);
	VHAL_CHECK(isn != 0U);

	VHAL_CHECK_EQ(host.CloseTcpListener(old.Value()), ResultStatus::ok);
	std::size_t reset = LastSentTcpIndex(link);
	VHAL_CHECK(reset < link.SentCount());
	VHAL_CHECK_EQ(SentFlags(link, reset), tcpRst);
	VHAL_CHECK_EQ(SentSequence(link, reset), isn + 1U);

	Result<TcpIp::TcpListener> reopened = host.ListenTcp(listenPort);
	VHAL_CHECK(reopened.IsOk());
	VHAL_CHECK(Deliver(link, AckOf(peerFirst, listenPort, 1001U, isn, addressA)));
	host.Poll();
	std::size_t answer = LastSentTcpIndex(link);
	VHAL_CHECK(answer > reset);
	VHAL_CHECK_EQ(SentFlags(link, answer), tcpRst);
	VHAL_CHECK_EQ(SentSequence(link, answer), isn + 1U);
	VHAL_CHECK_EQ(ErrorOf(host.AcceptTcp(reopened.Value())), ResultStatus::timeout);
	VHAL_CHECK_EQ(host.GetTcpStatistics().connectionsAccepted, 0U);
	VHAL_CHECK_EQ(ErrorOf(host.AcceptTcp(old.Value())), ResultStatus::notExist);
}


// AcceptTcp hands out the connections in the order in which they were established, not the order of their SYNs, and the order goes on after
// the first ones were accepted.
static void AcceptInOrderOfEstablishing() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceListeners host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	Result<TcpIp::TcpListener> listener = host.ListenTcp(listenPort);
	VHAL_CHECK(listener.IsOk());
	LearnPeer(host, link, peerFirst, macB);

	VHAL_CHECK(Deliver(link, SynFrom(peerFirst, 1000U, addressA, listenPort)));
	VHAL_CHECK(Deliver(link, SynFrom(peerSecond, 2000U, addressA, listenPort)));
	host.Poll();
	EstablishPending(host, link, peerSecond, 2000U);
	EstablishPending(host, link, peerFirst, 1000U);

	Result<TcpIp::TcpSocket> first = host.AcceptTcp(listener.Value());
	VHAL_CHECK(first.IsOk());
	VHAL_CHECK(host.StatusOf(first.Value()).Value().peer == peerSecond);
	Result<TcpIp::TcpSocket> second = host.AcceptTcp(listener.Value());
	VHAL_CHECK(second.IsOk());
	VHAL_CHECK(host.StatusOf(second.Value()).Value().peer == peerFirst);
	VHAL_CHECK_EQ(ErrorOf(host.AcceptTcp(listener.Value())), ResultStatus::timeout);

	VHAL_CHECK(Deliver(link, SynFrom(peerThird, 3000U, addressA, listenPort)));
	VHAL_CHECK(Deliver(link, SynFrom(peerFourth, 4000U, addressA, listenPort)));
	host.Poll();
	EstablishPending(host, link, peerFourth, 4000U);
	EstablishPending(host, link, peerThird, 3000U);

	Result<TcpIp::TcpSocket> third = host.AcceptTcp(listener.Value());
	VHAL_CHECK(third.IsOk());
	VHAL_CHECK(host.StatusOf(third.Value()).Value().peer == peerFourth);
	Result<TcpIp::TcpSocket> fourth = host.AcceptTcp(listener.Value());
	VHAL_CHECK(fourth.IsOk());
	VHAL_CHECK(host.StatusOf(fourth.Value()).Value().peer == peerThird);
	VHAL_CHECK_EQ(host.GetTcpStatistics().connectionsAccepted, 4U);
}


// A pending connection that the peer has filled with text and closed is handed out with its text, and the text is read before the end of the
// stream. A pending connection that the peer resets is freed, so its slot takes the next SYN.
static void PendingConnectionPeerEnds() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceListeners host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	Result<TcpIp::TcpListener> listener = host.ListenTcp(listenPort);
	VHAL_CHECK(listener.IsOk());
	LearnPeer(host, link, peerFirst, macB);

	VHAL_CHECK(Deliver(link, SynFrom(peerFirst, 1000U, addressA, listenPort)));
	host.Poll();
	EstablishPending(host, link, peerFirst, 1000U);
	uint32 isn = SynAckSequenceTo(link, 1001U);

	std::array<uint8, 5> text{ 'h', 'e', 'l', 'l', 'o' };
	TcpIp::TcpSegment data = MakeSegment(peerFirst.port, listenPort, 1001U, isn + 1U, static_cast<uint8>(tcpAck | tcpFin | tcpPsh), 4000U);
	data.data = std::span<const uint8>(text);
	VHAL_CHECK(Deliver(link, PeerSegment(macB, macA, addressB, addressA, data, 0x0401U)));
	host.Poll();

	Result<TcpIp::TcpSocket> accepted = host.AcceptTcp(listener.Value());
	VHAL_CHECK(accepted.IsOk());
	std::array<uint8, 16> received{};
	Result<uint32> got = host.ReceiveTcp(accepted.Value(), received);
	VHAL_CHECK(got.IsOk());
	VHAL_CHECK_EQ(got.Value(), 5U);
	VHAL_CHECK(std::equal(text.begin(), text.end(), received.begin()));
	VHAL_CHECK_EQ(ErrorOf(host.ReceiveTcp(accepted.Value(), received)), ResultStatus::connectionClosed);

	VHAL_CHECK(Deliver(link, SynFrom(peerSecond, 2000U, addressA, listenPort)));
	host.Poll();
	EstablishPending(host, link, peerSecond, 2000U);
	VHAL_CHECK(Deliver(link, PeerFrame(peerSecond, macB, macA, addressA, listenPort, 2001U, 0U, tcpRst, 4000U)));
	host.Poll();
	VHAL_CHECK_EQ(ErrorOf(host.AcceptTcp(listener.Value())), ResultStatus::timeout);

	VHAL_CHECK(Deliver(link, SynFrom(peerThird, 3000U, addressA, listenPort)));
	host.Poll();
	VHAL_CHECK(SentSynAckTo(link, 3001U));
}


// The local address decides which SYNs are taken: a SYN to another address, to the broadcast or from our own address gets no answer, and neither
// does one from an address that our connections could not reach (no gateway, another subnet). A SYN to a port with no listener draws a RST.
static void SynsThatAreNotTaken() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceOneListener host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	VHAL_CHECK(host.ListenTcp(listenPort).IsOk());
	LearnPeer(host, link, peerFirst, macB);
	std::size_t before = link.SentCount();

	VHAL_CHECK(Deliver(link, SynFrom(peerFirst, 1000U, addressX, listenPort)));
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), before);

	TcpIp::TcpSegment broadcastSyn = MakeSegment(peerFirst.port, listenPort, 1000U, 0U, tcpSyn, 4000U);
	VHAL_CHECK(Deliver(link, PeerSegment(macB, MacAddress{ { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF } }, addressB, Ipv4Address(255, 255, 255, 255), broadcastSyn, 0x0402U)));
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), before);

	VHAL_CHECK(Deliver(link, SynFrom(Endpoint{ addressA, 40000U }, 1000U, addressA, listenPort)));
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), before);

	VHAL_CHECK(Deliver(link, SynFrom(Endpoint{ Ipv4Address(10, 0, 0, 5), 40000U }, 1000U, addressA, listenPort)));
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), before);

	VHAL_CHECK(Deliver(link, SynFrom(peerFirst, 1000U, addressA, otherListenPort)));
	host.Poll();
	std::size_t reset = LastSentTcpIndex(link);
	VHAL_CHECK(reset < link.SentCount());
	VHAL_CHECK_EQ(SentFlags(link, reset), static_cast<uint8>(tcpRst | tcpAck));
	VHAL_CHECK_EQ(SentDestinationPort(link, reset), peerFirst.port);

	// A SYN,ACK to a listener is not a SYN: it is answered with a RST at its acknowledgment number, and it opens nothing.
	VHAL_CHECK(Deliver(link, PeerFrame(peerFirst, macB, macA, addressA, listenPort, 1000U, 5000U, static_cast<uint8>(tcpSyn | tcpAck), 4000U)));
	host.Poll();
	std::size_t answer = LastSentTcpIndex(link);
	VHAL_CHECK(answer > reset);
	VHAL_CHECK_EQ(SentFlags(link, answer), tcpRst);
	VHAL_CHECK_EQ(SentSequence(link, answer), 5000U);
}


// An address change fails the pending connections, and their slots are free: the next two SYNs to the new address are answered.
static void AddressChangeFailsPending() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceOneListener host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	VHAL_CHECK(host.ListenTcp(listenPort).IsOk());
	LearnPeer(host, link, peerFirst, macB);

	VHAL_CHECK(Deliver(link, SynFrom(peerFirst, 1000U, addressA, listenPort)));
	VHAL_CHECK(Deliver(link, SynFrom(peerSecond, 2000U, addressA, listenPort)));
	host.Poll();
	VHAL_CHECK(SentSynAckTo(link, 2001U));

	VHAL_CHECK_EQ(host.SetAddress(newAddress, netmask24, noAddress), ResultStatus::ok);
	VHAL_CHECK(Deliver(link, SynFrom(peerThird, 3000U, newAddress, listenPort)));
	VHAL_CHECK(Deliver(link, SynFrom(peerFourth, 4000U, newAddress, listenPort)));
	host.Poll();
	VHAL_CHECK(SentSynAckTo(link, 3001U));
	VHAL_CHECK(SentSynAckTo(link, 4001U));
}


// A listener and an active connection on one port: a SYN from the connection's peer goes to the connection, and a SYN from another peer to the
// same port goes to the listener, which answers from that port.
static void ListenerAndActiveConnectionOnOnePort() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceListeners host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	VHAL_CHECK(host.ListenTcp(5000U).IsOk());
	Endpoint remote{ addressB, 9000U };
	LearnPeer(host, link, remote, macB);
	TcpIp::TcpSocketSettings settings;
	settings.localPort = 5000U;
	VHAL_CHECK(host.ConnectTcp(remote, settings).IsOk());

	VHAL_CHECK(Deliver(link, SynFrom(Endpoint{ addressB, 6000U }, 1000U, addressA, 5000U)));
	host.Poll();
	std::size_t answer = LastSentTcpIndex(link);
	VHAL_CHECK(answer < link.SentCount());
	VHAL_CHECK_EQ(SentSourcePort(link, answer), 5000U);
	VHAL_CHECK_EQ(SentDestinationPort(link, answer), 6000U);
	VHAL_CHECK_EQ(SentAcknowledgment(link, answer), 1001U);
}


// A server on one interface and a client on the other, over the simulated wire: 100 KB each way through the rings of 2048 bytes, the accept on
// the server, and a simultaneous close from both sides. Both slots are free after the TIME-WAIT of 60 seconds.
struct PairState {
	TcpIp::TcpSocket clientSocket;
	TcpIp::TcpSocket serverSocket;
	bool accepted = false;
	std::size_t sentClient = 0U;
	std::size_t sentServer = 0U;
	std::size_t receivedClient = 0U;
	std::size_t receivedServer = 0U;
};


inline std::array<uint8, transferBytes> clientOut{};
inline std::array<uint8, transferBytes> serverOut{};
inline std::array<uint8, transferBytes> clientIn{};
inline std::array<uint8, transferBytes> serverIn{};


static void StepPair(TcpInterfaceOneListener& client, TcpInterfaceOneListener& server, TcpIp::TcpListener listener, PairState& state) {
	simulatedNowMs += 1U;
	if (!state.accepted) {
		Result<TcpIp::TcpSocket> accepted = server.AcceptTcp(listener);
		if (accepted.IsOk()) {
			state.serverSocket = accepted.Value();
			state.accepted = true;
		}
	}

	if (state.sentClient < transferBytes) {
		Result<uint32> accepted = client.SendTcp(state.clientSocket, std::span<const uint8>(clientOut.data() + state.sentClient, transferBytes - state.sentClient));
		if (accepted.IsOk()) {
			state.sentClient += accepted.Value();
		}
	}

	if (state.accepted && state.sentServer < transferBytes) {
		Result<uint32> accepted = server.SendTcp(state.serverSocket, std::span<const uint8>(serverOut.data() + state.sentServer, transferBytes - state.sentServer));
		if (accepted.IsOk()) {
			state.sentServer += accepted.Value();
		}
	}

	client.Poll();
	server.Poll();
	client.Poll();
	server.Poll();

	std::array<uint8, 512> chunk{};
	Result<uint32> gotClient = client.ReceiveTcp(state.clientSocket, chunk);
	if (gotClient.IsOk()) {
		std::copy(chunk.begin(), chunk.begin() + gotClient.Value(), clientIn.begin() + static_cast<std::ptrdiff_t>(state.receivedClient));
		state.receivedClient += gotClient.Value();
	}

	if (state.accepted) {
		Result<uint32> gotServer = server.ReceiveTcp(state.serverSocket, chunk);
		if (gotServer.IsOk()) {
			std::copy(chunk.begin(), chunk.begin() + gotServer.Value(), serverIn.begin() + static_cast<std::ptrdiff_t>(state.receivedServer));
			state.receivedServer += gotServer.Value();
		}
	}
}


static void ServerAndClientOverTheWire() {
	simulatedNowMs = 1000U;
	SimulatedLink linkClient(macA);
	SimulatedLink linkServer(macB);
	SimulatedLink::Connect(linkClient, linkServer);
	TcpInterfaceOneListener client(linkClient);
	TcpInterfaceOneListener server(linkServer);
	VHAL_CHECK_EQ(client.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	VHAL_CHECK_EQ(server.SetAddress(addressB, netmask24, noAddress), ResultStatus::ok);
	Result<TcpIp::TcpListener> listener = server.ListenTcp(listenPort);
	VHAL_CHECK(listener.IsOk());

	for (std::size_t index = 0U; index < transferBytes; index++) {
		clientOut[index] = static_cast<uint8>(index * 7U + 3U);
		serverOut[index] = static_cast<uint8>(index * 13U + 101U);
	}

	PairState state;
	Result<TcpIp::TcpSocket> opened = client.ConnectTcp(Endpoint{ addressB, listenPort });
	VHAL_CHECK(opened.IsOk());
	state.clientSocket = opened.Value();
	for (std::size_t round = 0U; round < 40000U && (state.receivedClient < transferBytes || state.receivedServer < transferBytes); round++) {
		StepPair(client, server, listener.Value(), state);
	}

	VHAL_CHECK(state.accepted);
	VHAL_CHECK_EQ(state.receivedClient, transferBytes);
	VHAL_CHECK_EQ(state.receivedServer, transferBytes);
	VHAL_CHECK(clientIn == serverOut);
	VHAL_CHECK(serverIn == clientOut);

	VHAL_CHECK_EQ(client.CloseTcp(state.clientSocket), ResultStatus::ok);
	VHAL_CHECK_EQ(server.CloseTcp(state.serverSocket), ResultStatus::ok);
	for (std::size_t round = 0U; round < 200U; round++) {
		StepPair(client, server, listener.Value(), state);
	}

	simulatedNowMs += 60000U;
	client.Poll();
	server.Poll();
	VHAL_CHECK(client.ConnectTcp(Endpoint{ addressB, 9U }).IsOk());
	VHAL_CHECK(server.ConnectTcp(Endpoint{ addressA, 9U }).IsOk());
}


// A SYN from a frame of the given source MAC address, to the host's port.
static TestFrame SynFromMac(MacAddress mac, Endpoint peer, Ipv4Address hostAddress, uint16 hostPort, uint32 sequence) {
	TcpIp::TcpSegment syn = MakeSegment(peer.port, hostPort, sequence, 0U, tcpSyn, 4000U);
	syn.maximumSegmentSize = 1460U;
	return PeerSegment(mac, macA, peer.address, hostAddress, syn, 0x0400U);
}


// The number of ARP frames in the log.
static std::size_t SentArpCount(const SimulatedLink& link) {
	std::size_t total = link.SentCount();
	std::size_t first = total > SimulatedLink::logDepth ? total - SimulatedLink::logDepth : 0U;
	std::size_t count = 0U;
	for (std::size_t index = first; index < total; index++) {
		if (EtherTypeOf(link.SentFrame(index)) == 0x0806U) {
			count++;
		}
	}

	return count;
}


// A half-open connection of a listener is answered with the MAC address of the SYN's frame: the SYN,ACK and its retransmission go there at
// once, with no ARP request and no place in the pending table, since the stack has never learned the peer. The MAC is not put in the cache, so
// the text after the handshake waits for an ARP reply like any other.
static void HalfOpenAnswersFrameMac() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceListeners host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	Result<TcpIp::TcpListener> listener = host.ListenTcp(listenPort);
	VHAL_CHECK(listener.IsOk());

	std::size_t before = link.SentCount();
	std::size_t arpStart = SentArpCount(link);
	VHAL_CHECK(Deliver(link, SynFromMac(macB, peerFirst, addressA, listenPort, 1000U)));
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), before + 1U);
	std::size_t synAck = LastSentTcpIndex(link);
	VHAL_CHECK_EQ(synAck, before);
	VHAL_CHECK(DestinationOf(link.SentFrame(synAck)) == macB);
	VHAL_CHECK_EQ(SentFlags(link, synAck), static_cast<uint8>(tcpSyn | tcpAck));
	VHAL_CHECK_EQ(SentArpCount(link), arpStart);

	simulatedNowMs += 1000U;
	host.Poll();
	std::size_t again = LastSentTcpIndex(link);
	VHAL_CHECK(again > synAck);
	VHAL_CHECK(DestinationOf(link.SentFrame(again)) == macB);
	VHAL_CHECK_EQ(SentSequence(link, again), SentSequence(link, synAck));
	VHAL_CHECK_EQ(SentArpCount(link), arpStart);

	VHAL_CHECK(Deliver(link, AckOf(peerFirst, listenPort, 1001U, SentSequence(link, synAck), addressA)));
	host.Poll();
	Result<TcpIp::TcpSocket> accepted = host.AcceptTcp(listener.Value());
	VHAL_CHECK(accepted.IsOk());
	std::size_t arpBefore = SentArpCount(link);
	std::array<uint8, 4> data{ 1U, 2U, 3U, 4U };
	VHAL_CHECK(host.SendTcp(accepted.Value(), data).IsOk());
	host.Poll();
	VHAL_CHECK(SentArpCount(link) > arpBefore);
}


// While a half-open connection exists, its SYN,ACK does not take the one place of the pending table: an application's connect to a new host
// still queues its SYN for an ARP reply, and the ARP request for the new host goes out.
static void HalfOpenLeavesThePendingPlace() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceListeners host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	VHAL_CHECK(host.ListenTcp(listenPort).IsOk());

	VHAL_CHECK(Deliver(link, SynFromMac(macB, peerFirst, addressA, listenPort, 1000U)));
	host.Poll();
	std::size_t arpBefore = SentArpCount(link);
	Result<TcpIp::TcpSocket> other = host.ConnectTcp(Endpoint{ addressX, 9U });
	VHAL_CHECK(other.IsOk());
	VHAL_CHECK_EQ(SentArpCount(link), arpBefore + 1U);
}


// A SYN from a client behind the gateway: its source is off our subnet and its frame comes from the router's MAC address. The SYN,ACK goes to
// that MAC address with no ARP request.
static void GatewayClientAnsweredByFrameMac() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceListeners host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, addressB), ResultStatus::ok);
	VHAL_CHECK(host.ListenTcp(listenPort).IsOk());

	std::size_t before = link.SentCount();
	std::size_t arpStart = SentArpCount(link);
	VHAL_CHECK(Deliver(link, SynFromMac(macB, Endpoint{ Ipv4Address(10, 0, 0, 5), 40000U }, addressA, listenPort, 1000U)));
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), before + 1U);
	std::size_t synAck = LastSentTcpIndex(link);
	VHAL_CHECK(DestinationOf(link.SentFrame(synAck)) == macB);
	VHAL_CHECK_EQ(SentAcknowledgment(link, synAck), 1001U);
	VHAL_CHECK_EQ(SentArpCount(link), arpStart);
}


// A SYN whose frame has a group address as its source MAC gets no answer, as the resets of such frames get none.
static void GroupSourceSynGetsNoAnswer() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceListeners host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	VHAL_CHECK(host.ListenTcp(listenPort).IsOk());

	std::size_t before = link.SentCount();
	VHAL_CHECK(Deliver(link, SynFromMac(groupMac, peerFirst, addressA, listenPort, 1000U)));
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), before);
}


// The builder of the most listeners that the builder takes, and the builder with MulticastGroups(), whose frames to a multicast MAC address reach TCP.
inline constexpr auto BuildListenersMaximum() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(1U).TcpListeners(16U);
}


inline constexpr auto BuildListenersWithGroups() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(2U).TcpListeners(1U).Udp(1U).MulticastGroups();
}


using ListenersMaximum = TcpIp::Interface<&BuildListenersMaximum>;
using ListenersWithGroups = TcpIp::Interface<&BuildListenersWithGroups>;


// RFC 9293 section 3.10.7.2 with the rule of HandleTcp: a segment that is not for us (here, a source port of 0, which ConnectTcp refuses as a
// destination) is dropped in silence, so the SYN gets no SYN,ACK and no reset.
static void SynFromPortZeroGetsNoAnswer() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceListeners host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	VHAL_CHECK(host.ListenTcp(listenPort).IsOk());

	std::size_t before = link.SentCount();
	VHAL_CHECK(Deliver(link, SynFrom(Endpoint{ addressB, 0U }, 1000U, addressA, listenPort)));
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), before);
}


// A SYN with the RST flag, or with the ACK flag, is not the open of a listener (RFC 9293 section 3.10.7.2). The SYN with RST gets no answer, and the
// SYN,ACK gets the reset of RFC 9293 section 3.10.7.1 with SEQ = SEG.ACK.
static void SynWithResetOrAckIsNotAnOpen() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceListeners host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	VHAL_CHECK(host.ListenTcp(listenPort).IsOk());
	LearnPeer(host, link, peerFirst, macB);

	std::size_t before = link.SentCount();
	TcpIp::TcpSegment synReset = MakeSegment(peerFirst.port, listenPort, 1000U, 0U, static_cast<uint8>(tcpSyn | tcpRst), 4000U);
	VHAL_CHECK(Deliver(link, PeerSegment(macB, macA, addressB, addressA, synReset, 0x0400U)));
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), before);

	TcpIp::TcpSegment synAck = MakeSegment(peerFirst.port, listenPort, 1000U, 5000U, static_cast<uint8>(tcpSyn | tcpAck), 4000U);
	VHAL_CHECK(Deliver(link, PeerSegment(macB, macA, addressB, addressA, synAck, 0x0400U)));
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), before + 1U);
	std::size_t reset = LastSentTcpIndex(link);
	VHAL_CHECK_EQ(SentFlags(link, reset), tcpRst);
	VHAL_CHECK_EQ(SentSequence(link, reset), 5000U);
}


// RFC 9293 section 3.10.7.2 and the rule of HandleTcp for a half-open connection: the handshake is not over, so the listener does not hand it out.
// A retransmitted SYN, which reaches the connection in SYN-RECEIVED, does not make it accepted: only its ACK does.
static void HalfOpenIsNotAcceptedUntilItsAck() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceListeners host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	Result<TcpIp::TcpListener> listener = host.ListenTcp(listenPort);
	VHAL_CHECK(listener.IsOk());
	LearnPeer(host, link, peerFirst, macB);

	VHAL_CHECK(Deliver(link, SynFrom(peerFirst, 1000U, addressA, listenPort)));
	host.Poll();
	VHAL_CHECK(Deliver(link, SynFrom(peerFirst, 1000U, addressA, listenPort)));
	host.Poll();
	VHAL_CHECK_EQ(ErrorOf(host.AcceptTcp(listener.Value())), ResultStatus::timeout);

	EstablishPending(host, link, peerFirst, 1000U);
	VHAL_CHECK(host.AcceptTcp(listener.Value()).IsOk());
}


// The ephemeral port of a listener comes from the counter of the search (TcpConnectionTable::ChooseListenerPort): a port that a busy slot holds
// is skipped, even when no listener has it. The first listener takes the first candidate, so the next candidate is the next port: a connection
// holds it, and the second listener must not take it.
static void EphemeralListenerPortSkipsAConnectionPort() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceListeners host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	Result<TcpIp::TcpListener> first = host.ListenTcp(0U);
	VHAL_CHECK(first.IsOk());
	uint16 nextCandidate = static_cast<uint16>(host.LocalPortOf(first.Value()).Value() + 1U);
	LearnPeer(host, link, peerFirst, macB);

	TcpIp::TcpSocketSettings settings;
	settings.localPort = nextCandidate;
	VHAL_CHECK(host.ConnectTcp(peerFirst, settings).IsOk());
	Result<TcpIp::TcpListener> second = host.ListenTcp(0U);
	VHAL_CHECK(second.IsOk());
	VHAL_CHECK(host.LocalPortOf(second.Value()).Value() != nextCandidate);
}


// connectionsOpened counts the passive opens of the listeners as well as the active ones (TcpSocket.h). A SYN that finds no room is counted in
// connectionsDropped only, so the third SYN of a backlog of two adds to the drops and not to the opens.
static void PassiveOpensAreCountedAsOpened() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceListeners host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	Result<TcpIp::TcpListener> listener = host.ListenTcp(listenPort);
	VHAL_CHECK(listener.IsOk());
	LearnPeer(host, link, peerFirst, macB);

	VHAL_CHECK(Deliver(link, SynFrom(peerFirst, 1000U, addressA, listenPort)));
	VHAL_CHECK(Deliver(link, SynFrom(peerSecond, 2000U, addressA, listenPort)));
	host.Poll();
	VHAL_CHECK_EQ(host.GetTcpStatistics().connectionsOpened, 2U);

	VHAL_CHECK(Deliver(link, SynFrom(peerThird, 3000U, addressA, listenPort)));
	host.Poll();
	VHAL_CHECK_EQ(host.GetTcpStatistics().connectionsOpened, 2U);
	VHAL_CHECK_EQ(host.GetTcpStatistics().connectionsDropped, 1U);
}


// The listener's noDelay is the connection's (RFC 9293 section 3.7.4 is the Nagle rule, which the connection keeps unless noDelay is set): with it,
// the second small write goes out while the first is not acknowledged.
static void PassiveNoDelayIsKept() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceOneListener host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	TcpIp::TcpListenerSettings settings;
	settings.noDelay = true;
	Result<TcpIp::TcpListener> listener = host.ListenTcp(listenPort, settings);
	VHAL_CHECK(listener.IsOk());
	LearnPeer(host, link, peerFirst, macB);

	VHAL_CHECK(Deliver(link, SynFrom(peerFirst, 1000U, addressA, listenPort)));
	host.Poll();
	std::size_t synAck = LastSentTcpIndex(link);
	VHAL_CHECK(Deliver(link, AckOf(peerFirst, listenPort, 1001U, SentSequence(link, synAck), addressA)));
	host.Poll();
	Result<TcpIp::TcpSocket> accepted = host.AcceptTcp(listener.Value());
	VHAL_CHECK(accepted.IsOk());

	std::array<uint8, 1U> first{ 'a' };
	std::array<uint8, 1U> second{ 'b' };
	VHAL_CHECK(host.SendTcp(accepted.Value(), first).IsOk());
	host.Poll();
	std::size_t sent = CountSentTcp(link);
	VHAL_CHECK(host.SendTcp(accepted.Value(), second).IsOk());
	host.Poll();
	VHAL_CHECK_EQ(CountSentTcp(link), sent + 1U);
}


// RFC 1122 section 4.2.3.6: an idle connection with keep-alive sends an empty segment with SEG.SEQ = SND.NXT - 1 once keepAliveMs has passed since
// the last arrival. A passive connection keeps the listener's keep-alive.
static void PassiveKeepAliveProbesAnIdleConnection() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceOneListener host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	TcpIp::TcpListenerSettings settings;
	settings.keepAliveMs = 5000U;
	Result<TcpIp::TcpListener> listener = host.ListenTcp(listenPort, settings);
	VHAL_CHECK(listener.IsOk());
	LearnPeer(host, link, peerFirst, macB);

	VHAL_CHECK(Deliver(link, SynFrom(peerFirst, 1000U, addressA, listenPort)));
	host.Poll();
	std::size_t synAck = LastSentTcpIndex(link);
	VHAL_CHECK(Deliver(link, AckOf(peerFirst, listenPort, 1001U, SentSequence(link, synAck), addressA)));
	host.Poll();

	simulatedNowMs = 6001U;
	std::size_t before = CountSentTcp(link);
	host.Poll();
	VHAL_CHECK_EQ(CountSentTcp(link), before + 1U);
	std::size_t probe = LastSentTcpIndex(link);
	VHAL_CHECK_EQ(SentFlags(link, probe), tcpAck);
	VHAL_CHECK_EQ(SentSequence(link, probe), SentSequence(link, synAck));
}


// A frame to a multicast MAC address that carries a TCP segment to our address is not for us (HandleTcp): it gets no answer, as a broadcast does.
static void GroupDestinationMacGetsNoAnswer() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	ListenersWithGroups host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	VHAL_CHECK(host.ListenTcp(listenPort).IsOk());

	TcpIp::TcpSegment syn = MakeSegment(peerFirst.port, listenPort, 1000U, 0U, tcpSyn, 4000U);
	syn.maximumSegmentSize = 1460U;
	std::size_t before = link.SentCount();
	VHAL_CHECK(Deliver(link, PeerSegment(macB, groupMac, addressB, addressA, syn, 0x0400U)));
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), before);
}


// The most listeners that the builder takes: sixteen listen at once, and the seventeenth finds no free one.
static void SixteenListenersAtOnce() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	ListenersMaximum host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	for (uint32 index = 0U; index < 16U; index++) {
		VHAL_CHECK(host.ListenTcp(0U).IsOk());
	}

	VHAL_CHECK_EQ(ErrorOf(host.ListenTcp(0U)), ResultStatus::busy);
}


// The MSS option of the peer's SYN sets the send segment of a passive connection (RFC 9293 section 3.7.1): the first data segment that the
// listener's connection sends carries exactly the 1000 bytes that the peer announced, and not the default of the connection.
static void PassiveOpenUsesThePeerMss() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceOneListener host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	Result<TcpIp::TcpListener> listener = host.ListenTcp(listenPort);
	VHAL_CHECK(listener.IsOk());
	LearnPeer(host, link, peerFirst, macB);

	TcpIp::TcpSegment syn = MakeSegment(peerFirst.port, listenPort, 1000U, 0U, tcpSyn, 4000U);
	syn.maximumSegmentSize = 1000U;
	VHAL_CHECK(Deliver(link, PeerSegment(macB, macA, addressB, addressA, syn, 0x0400U)));
	host.Poll();
	std::size_t synAck = LastSentTcpIndex(link);
	VHAL_CHECK(Deliver(link, AckOf(peerFirst, listenPort, 1001U, SentSequence(link, synAck), addressA)));
	host.Poll();
	Result<TcpIp::TcpSocket> accepted = host.AcceptTcp(listener.Value());
	VHAL_CHECK(accepted.IsOk());

	std::array<uint8, 1400U> bulk{};
	std::size_t before = link.SentCount();
	VHAL_CHECK(host.SendTcp(accepted.Value(), bulk).IsOk());
	host.Poll();
	bool found = false;
	for (std::size_t index = before; index < link.SentCount() && !found; index++) {
		if (!SentIsTcp(link, index) || ReadBe16(link.SentFrame(index), 16U) == 40U) {
			continue;
		}

		VHAL_CHECK_EQ(ReadBe16(link.SentFrame(index), 16U) - 40U, 1000U);
		found = true;
	}

	VHAL_CHECK(found);
}


// A half-open connection answers at once, even while a packet waits for the ARP reply of its peer: its SYN,ACK goes to the MAC address of the
// frame, which needs no reply, and it takes no place of the pending table (SendSlotOutput). The packet that waits is the SYN of a connect to
// the same peer address, so the next hop is the same.
static void HalfOpenAnswersWhileAPacketWaitsForItsPeer() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceListeners host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	VHAL_CHECK(host.ListenTcp(listenPort).IsOk());
	VHAL_CHECK(host.ConnectTcp(Endpoint{ addressB, 9U }).IsOk());
	std::size_t before = link.SentCount();
	VHAL_CHECK(Deliver(link, SynFromMac(macB, peerFirst, addressA, listenPort, 1000U)));
	host.Poll();
	std::size_t synAck = LastSentTcpIndex(link);
	VHAL_CHECK(synAck >= before);
	VHAL_CHECK_EQ(SentFlags(link, synAck), static_cast<uint8>(tcpSyn | tcpAck));
	VHAL_CHECK(DestinationOf(link.SentFrame(synAck)) == macB);
}


// CloseTcpListener aborts the connection that nobody accepted, and the abort is the failure of that connection: it is counted once
// (CountTcpFailure in CloseTcpListener).
static void CloseOfAListenerCountsItsWaitingConnection() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceListeners host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	Result<TcpIp::TcpListener> listener = host.ListenTcp(listenPort);
	VHAL_CHECK(listener.IsOk());
	LearnPeer(host, link, peerFirst, macB);
	VHAL_CHECK(Deliver(link, SynFrom(peerFirst, 1000U, addressA, listenPort)));
	host.Poll();
	VHAL_CHECK_EQ(host.GetTcpStatistics().connectionsFailed, 0U);

	VHAL_CHECK_EQ(host.CloseTcpListener(listener.Value()), ResultStatus::ok);
	VHAL_CHECK_EQ(host.GetTcpStatistics().connectionsFailed, 1U);
}


int main() {
	HalfOpenAnswersWhileAPacketWaitsForItsPeer();
	CloseOfAListenerCountsItsWaitingConnection();
	PassiveOpenUsesThePeerMss();
	SynFromPortZeroGetsNoAnswer();
	SynWithResetOrAckIsNotAnOpen();
	HalfOpenIsNotAcceptedUntilItsAck();
	EphemeralListenerPortSkipsAConnectionPort();
	PassiveOpensAreCountedAsOpened();
	PassiveNoDelayIsKept();
	PassiveKeepAliveProbesAnIdleConnection();
	GroupDestinationMacGetsNoAnswer();
	SixteenListenersAtOnce();
	HalfOpenAnswersFrameMac();
	HalfOpenLeavesThePendingPlace();
	GatewayClientAnsweredByFrameMac();
	GroupSourceSynGetsNoAnswer();
	PassiveOpenFrames();
	ListenAndAcceptWithoutAddress();
	ListenerRefusals();
	EphemeralListenPorts();
	ExistingConnectionFirst();
	BacklogDropsSilently();
	ResetAndHandshakeTimeoutFreeSlots();
	IcmpQuotesSynAck();
	ListenerCloseAndReopen();
	AcceptInOrderOfEstablishing();
	PendingConnectionPeerEnds();
	SynsThatAreNotTaken();
	AddressChangeFailsPending();
	ListenerAndActiveConnectionOnOnePort();
	ServerAndClientOverTheWire();
	return VhalCheck::Finish("TestInterfaceTcpListeners");
}
