#include "TcpInterfaceTestSupport.h"
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Protocols/Network/TcpIp/TcpSegment.h>
#include <Protocols/Network/TcpIp/TcpSocket.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <cstddef>
#include <cstdio>
#include <span>
#include <string>


// A passively opened connection with TcpOutOfOrder, where the application closes over a hole in the received stream. The peer sends a first
// segment that is lost, a second one that is written ahead, and maybe its FIN behind them. Then the application calls CloseTcp. The tests check
// what the peer receives from our side and whether the peer can end its own side: the RST when bytes are held unread (RFC 2525 section 2.17), and
// the FIN otherwise, with its acknowledgment at the hole, and the RST that the peer's retransmission of the hole draws from the TIME-WAIT
// entry of the released connection (RFC 9293 section 3.10.7.4, and the table's step for new text after a release).
using namespace InterfaceTest;


inline constexpr uint16 outOfOrderPort = 80U;
inline constexpr uint32 outOfOrderPeerIsn = 5000U;
inline constexpr Endpoint outOfOrderPeer{ addressB, peerPort };


inline constexpr auto BuildOutOfOrderServer() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(2U).TcpListeners(1U).TcpOutOfOrder(4U).Statistics();
}


using OutOfOrderServer = TcpIp::Interface<&BuildOutOfOrderServer>;


// A segment of the peer to our port, with text.
static TestFrame PeerData(uint32 sequence, uint32 acknowledgment, uint8 flags, const std::string& text) {
	TcpIp::TcpSegment segment = MakeSegment(outOfOrderPeer.port, outOfOrderPort, sequence, acknowledgment, flags, 4096U);
	segment.data = std::span<const uint8>(reinterpret_cast<const uint8 *>(text.data()), text.size());
	return PeerSegment(macB, macA, outOfOrderPeer.address, addressA, segment, 0x0700U);
}


// The frames that the link sent since from, and the last TCP frame's fields.
struct SentSummary {
	std::size_t frames = 0U;
	uint8 flags = 0U;
	uint32 sequence = 0U;
	uint32 acknowledgment = 0U;
};


static SentSummary SummaryFrom(const SimulatedLink& link, std::size_t from) {
	SentSummary summary;
	for (std::size_t index = from; index < link.SentCount(); index++) {
		if (SentIsTcp(link, index)) {
			summary.frames++;
			summary.flags = SentFlags(link, index);
			summary.sequence = SentSequence(link, index);
			summary.acknowledgment = SentAcknowledgment(link, index);
		}
	}

	return summary;
}


// Passive open to an accepted connection: the peer's SYN, our SYN,ACK, the peer's ACK, and AcceptTcp. Out: our initial sequence number.
static TcpIp::TcpSocket EstablishPassive(OutOfOrderServer& host, SimulatedLink& link, TcpIp::TcpListener listener, uint32& ourIsn) {
	LearnPeer(host, link, outOfOrderPeer, macB);
	TcpIp::TcpSegment syn = MakeSegment(outOfOrderPeer.port, outOfOrderPort, outOfOrderPeerIsn, 0U, tcpSyn, 4096U);
	syn.maximumSegmentSize = 1460U;
	VHAL_CHECK(Deliver(link, PeerSegment(macB, macA, outOfOrderPeer.address, addressA, syn, 0x0700U)));
	host.Poll();
	std::size_t synAck = LastSentTcpIndex(link);
	VHAL_CHECK_EQ(SentFlags(link, synAck), static_cast<uint8>(tcpSyn | tcpAck));
	ourIsn = SentSequence(link, synAck);
	VHAL_CHECK(Deliver(link, PeerFrame(outOfOrderPeer, macB, macA, addressA, outOfOrderPort, outOfOrderPeerIsn + 1U, ourIsn + 1U, tcpAck, 4096U)));
	host.Poll();
	Result<TcpIp::TcpSocket> accepted = host.AcceptTcp(listener);
	VHAL_CHECK(accepted.IsOk());
	return accepted.Value();
}


// Delivers a frame of the peer and polls the host.
static void Settle(OutOfOrderServer& host, SimulatedLink& link, const TestFrame& frame) {
	VHAL_CHECK(Deliver(link, frame));
	host.Poll();
}


// True while the table holds an entry for our port and the peer (a ConnectTcp to the port is refused with addressAlreadyInUse). A connection
// that the test opens when there is no entry is let go at once.
static bool ServerEntryHeld(OutOfOrderServer& host) {
	TcpIp::TcpSocketSettings settings;
	settings.localPort = outOfOrderPort;
	Result<TcpIp::TcpSocket> opened = host.ConnectTcp(outOfOrderPeer, settings);
	if (opened.IsErr()) {
		return opened.Error() == ResultStatus::addressAlreadyInUse;
	}

	static_cast<void>(host.CloseTcp(opened.Value()));
	return false;
}


// The first segment, of 100 bytes, is lost. The second one, of 100 bytes, is written ahead, and the peer's FIN follows it. The application closes
// with nothing unread, the held bytes beyond the hole, so the connection is released and the FIN goes out behind the hole.
static void HoleAndWrittenAheadTextThenClose() {
	std::printf("hole with text written ahead, then CloseTcp\n");
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	OutOfOrderServer host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	TcpIp::TcpListener listener = host.ListenTcp(outOfOrderPort).Value();
	uint32 ourIsn = 0U;
	TcpIp::TcpSocket socket = EstablishPassive(host, link, listener, ourIsn);

	std::size_t from = link.SentCount();
	Settle(host, link, PeerData(outOfOrderPeerIsn + 101U, ourIsn + 1U, tcpAck, std::string(100U, 'b')));
	SentSummary duplicate = SummaryFrom(link, from);
	VHAL_CHECK_EQ(duplicate.frames, 1U);
	VHAL_CHECK_EQ(duplicate.flags, tcpAck);
	VHAL_CHECK_EQ(duplicate.acknowledgment, outOfOrderPeerIsn + 1U);
	Settle(host, link, PeerData(outOfOrderPeerIsn + 201U, ourIsn + 1U, static_cast<uint8>(tcpFin | tcpAck), std::string()));

	// The bytes beyond the hole are not readable, so the close does not count them as unread: it sends a FIN at the hole, not a RST.
	uint32 ourFinNext = ourIsn + 2U;
	std::size_t from2 = link.SentCount();
	VHAL_CHECK_EQ(host.CloseTcp(socket), ResultStatus::ok);
	SentSummary close = SummaryFrom(link, from2);
	VHAL_CHECK_EQ(close.frames, 1U);
	VHAL_CHECK_EQ(close.flags, static_cast<uint8>(tcpFin | tcpAck));
	VHAL_CHECK_EQ(close.sequence, ourIsn + 1U);
	VHAL_CHECK_EQ(close.acknowledgment, outOfOrderPeerIsn + 1U);

	// The peer acknowledges our FIN. Its own FIN is at 201, so its next byte is 202. The released connection now waits in the table, and the
	// peer's retransmission of the hole is new text there, which draws a RST.
	Settle(host, link, PeerFrame(outOfOrderPeer, macB, macA, addressA, outOfOrderPort, outOfOrderPeerIsn + 202U, ourFinNext, tcpAck, 4096U));
	VHAL_CHECK(ServerEntryHeld(host));
	from2 = link.SentCount();
	Settle(host, link, PeerData(outOfOrderPeerIsn + 1U, ourFinNext, tcpAck, std::string(100U, 'a')));
	SentSummary retransmission = SummaryFrom(link, from2);
	VHAL_CHECK_EQ(retransmission.frames, 1U);
	VHAL_CHECK((retransmission.flags & tcpRst) != 0U);
	VHAL_CHECK(!ServerEntryHeld(host));
}


// The first segment is lost, and the peer's FIN is written behind it with no text. The FIN is remembered, nothing is unread, and the application
// closes. The FIN goes out with an acknowledgment at the hole. The peer acknowledges our FIN and the released connection waits in the table for
// the peer's FIN; the peer's retransmission of the hole is new text to the released entry, so the entry answers with a RST, and it is gone.
static void RememberedFinBehindHoleThenClose() {
	std::printf("remembered FIN behind a hole, then CloseTcp\n");
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	OutOfOrderServer host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	TcpIp::TcpListener listener = host.ListenTcp(outOfOrderPort).Value();
	uint32 ourIsn = 0U;
	TcpIp::TcpSocket socket = EstablishPassive(host, link, listener, ourIsn);

	std::size_t from = link.SentCount();
	Settle(host, link, PeerData(outOfOrderPeerIsn + 101U, ourIsn + 1U, static_cast<uint8>(tcpFin | tcpAck), std::string()));
	SentSummary behindHole = SummaryFrom(link, from);
	VHAL_CHECK_EQ(behindHole.frames, 1U);
	VHAL_CHECK_EQ(behindHole.flags, tcpAck);
	VHAL_CHECK_EQ(behindHole.acknowledgment, outOfOrderPeerIsn + 1U);

	from = link.SentCount();
	VHAL_CHECK_EQ(host.CloseTcp(socket), ResultStatus::ok);
	SentSummary close = SummaryFrom(link, from);
	VHAL_CHECK_EQ(close.frames, 1U);
	VHAL_CHECK_EQ(close.flags, static_cast<uint8>(tcpFin | tcpAck));
	VHAL_CHECK_EQ(close.sequence, ourIsn + 1U);
	VHAL_CHECK_EQ(close.acknowledgment, outOfOrderPeerIsn + 1U);
	uint32 ourFinNext = ourIsn + 2U;

	// The peer's ACK of our FIN: its sequence is past its own FIN, which is in our window.
	Settle(host, link, PeerFrame(outOfOrderPeer, macB, macA, addressA, outOfOrderPort, outOfOrderPeerIsn + 102U, ourFinNext, tcpAck, 4096U));
	VHAL_CHECK(ServerEntryHeld(host));

	from = link.SentCount();
	Settle(host, link, PeerData(outOfOrderPeerIsn + 1U, ourFinNext, tcpAck, std::string(100U, 'a')));
	SentSummary retransmission = SummaryFrom(link, from);
	VHAL_CHECK_EQ(retransmission.frames, 1U);
	VHAL_CHECK((retransmission.flags & tcpRst) != 0U);
	VHAL_CHECK(!ServerEntryHeld(host));
}


int main() {
	HoleAndWrittenAheadTextThenClose();
	RememberedFinBehindHoleThenClose();
	return VhalCheck::Finish("TestTcpPassiveOutOfOrderClose");
}
