#include "TcpInterfaceTestSupport.h"
#include "TcpMemoryTestAccess.h"
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/TcpSegment.h>
#include <Protocols/Network/TcpIp/TcpSocket.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <array>
#include <cstddef>
#include <span>


// A TIME-WAIT entry whose lifetime has passed, and a segment for it that comes before the interface has run any poll since: the entry must not
// answer (RFC 9293 section 3.10.7.4 gives an answer only in TIME-WAIT), and the segment goes to the no-connection rules, which send a reset for
// a segment with an ACK. The table removes the entry at the first lookup after its time (TcpTimeWaitTable::Find), since a poll that runs later
// expires the entries by itself. The control is the same segment one millisecond before the lifetime ends, which the entry answers with an ACK.
using namespace InterfaceTest;


namespace {


inline constexpr uint16 expiryServerPort = 80U;
inline constexpr uint32 expiryPeerIsn = 20480U;
inline constexpr Endpoint expiryPeer{ addressB, peerPort };
inline constexpr uint32 expiryStartMs = 1000U;
// The lifetime of an entry is two maximum segment lifetimes, and the test's maximum segment lifetime is one second.
inline constexpr uint32 expiryLifetimeMs = 2000U;


inline constexpr auto BuildExpiryHost() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(1U).TcpMaximumSegmentLifetimeMs(1000U);
}


using ExpiryHost = TcpIp::Interface<&BuildExpiryHost>;


// The port that a ConnectTcp to the peer names: refused with addressAlreadyInUse while an entry of the table holds its four-tuple.
ResultStatus ConnectWithPort(ExpiryHost& host, uint16 localPort, Endpoint peer) {
	TcpIp::TcpSocketSettings settings;
	settings.localPort = localPort;
	Result<TcpIp::TcpSocket> opened = host.ConnectTcp(peer, settings);
	if (opened.IsErr()) {
		return opened.Error();
	}

	return ResultStatus::ok;
}


// Opens a connection to the peer with the scripted handshake and closes it from our side, and the peer ACKs our FIN: the connection is released in
// FIN-WAIT-2, and the table holds its four-tuple from the moment of the close.
void OpenAndCloseFirst(ExpiryHost& host, SimulatedLink& link, uint16& localPort, uint32& localSequence, uint32& peerNext) {
	TcpIp::TcpSocket socket = OpenScripted(host, link, expiryPeer, macB, expiryPeerIsn, 4096U, 1460U, TcpIp::TcpSocketSettings{}, localPort, localSequence);
	VHAL_CHECK(socket.IsValid());
	VHAL_CHECK_EQ(host.CloseTcp(socket), ResultStatus::ok);
	std::size_t fin = LastSentTcpIndex(link);
	VHAL_CHECK_EQ(SentFlags(link, fin), static_cast<uint8>(tcpFin | tcpAck));
	peerNext = expiryPeerIsn + 1U;
	VHAL_CHECK(Deliver(link, PeerFrame(expiryPeer, macB, macA, addressA, localPort, peerNext, localSequence + 2U, tcpAck, 4096U)));
	host.Poll();
}


// Runs the scenario: the entry is made at expiryStartMs, and one byte of old text (before the peer's next byte) arrives at deliverMs, with the
// first poll after that moment. Out: the frame that the interface sent for the segment, or the count of frames when it sent none.
void DeliverOldTextAt(uint32 deliverMs, bool& sentAnything, uint8& answerFlags, uint32& answerAcknowledgment, uint32& answerSequence) {
	simulatedNowMs = expiryStartMs;
	SimulatedLink link(macA);
	ExpiryHost host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	uint16 localPort = 0U;
	uint32 localSequence = 0U;
	uint32 peerNext = 0U;
	OpenAndCloseFirst(host, link, localPort, localSequence, peerNext);
	VHAL_CHECK(Deliver(link, PeerFrame(expiryPeer, macB, macA, addressA, localPort, peerNext, localSequence + 2U, static_cast<uint8>(tcpFin | tcpAck), 4096U)));
	host.Poll();
	std::size_t before = link.SentCount();

	simulatedNowMs = deliverMs;
	std::array<uint8, 1U> text{ 'x' };
	TcpIp::TcpSegment old = MakeSegment(expiryPeer.port, localPort, peerNext - 1U, localSequence + 2U, static_cast<uint8>(tcpAck | tcpPsh), 4096U);
	old.data = std::span<const uint8>(text);
	VHAL_CHECK(Deliver(link, PeerSegment(macX, macA, addressB, addressA, old, 0x0402U)));
	host.Poll();

	sentAnything = link.SentCount() > before;
	if (sentAnything) {
		std::size_t answer = LastSentTcpIndex(link);
		answerFlags = SentFlags(link, answer);
		answerAcknowledgment = SentAcknowledgment(link, answer);
		answerSequence = SentSequence(link, answer);
	}

	VHAL_CHECK_EQ(link.SentCount(), before + (sentAnything ? 1U : 0U));
	if (deliverMs < expiryStartMs + expiryLifetimeMs) {
		VHAL_CHECK(ConnectWithPort(host, localPort, expiryPeer) == ResultStatus::addressAlreadyInUse);
	} else {
		VHAL_CHECK(ConnectWithPort(host, localPort, expiryPeer) == ResultStatus::ok);
	}
}


// One millisecond before the lifetime ends, the entry answers the old text with its ACK: the control of the next test.
void EntryAnswersOneMillisecondBeforeItsTime() {
	bool sentAnything = false;
	uint8 flags = 0U;
	uint32 acknowledgment = 0U;
	uint32 sequence = 0U;
	DeliverOldTextAt(expiryStartMs + expiryLifetimeMs - 1U, sentAnything, flags, acknowledgment, sequence);
	VHAL_CHECK(sentAnything);
	VHAL_CHECK_EQ(flags, tcpAck);
}


// At the moment the lifetime ends, with no poll since, the entry is gone: the old text draws the reset of the no-connection rules, and no ACK
// goes out from the entry. The four-tuple is free for a new connection at once.
void EntryDoesNotAnswerAtItsTimeWithoutAPoll() {
	bool sentAnything = false;
	uint8 flags = 0U;
	uint32 acknowledgment = 0U;
	uint32 sequence = 0U;
	DeliverOldTextAt(expiryStartMs + expiryLifetimeMs, sentAnything, flags, acknowledgment, sequence);
	VHAL_CHECK(sentAnything);
	VHAL_CHECK_EQ(flags, tcpRst);
}


// A released connection in FIN-WAIT-2 enters the table at its release, at 1000 ms, and the peer's FIN taken at 2000 ms starts the 2 MSL again
// (RFC 9293 section 3.10.7.4, TIME-WAIT). The entry is alive at 3000 ms, the time that the release alone would have ended it, and it is gone at
// 4000 ms, which is 2 MSL after the FIN.
void FinTakenStartsTheTwoMslAgain() {
	simulatedNowMs = expiryStartMs;
	SimulatedLink link(macA);
	ExpiryHost host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	uint16 localPort = 0U;
	uint32 localSequence = 0U;
	uint32 peerNext = 0U;
	OpenAndCloseFirst(host, link, localPort, localSequence, peerNext);

	simulatedNowMs = 2000U;
	VHAL_CHECK(Deliver(link, PeerFrame(expiryPeer, macB, macA, addressA, localPort, peerNext, localSequence + 2U, static_cast<uint8>(tcpFin | tcpAck), 4096U)));
	host.Poll();

	simulatedNowMs = expiryStartMs + expiryLifetimeMs;
	VHAL_CHECK(ConnectWithPort(host, localPort, expiryPeer) == ResultStatus::addressAlreadyInUse);

	simulatedNowMs = 2000U + expiryLifetimeMs;
	VHAL_CHECK(ConnectWithPort(host, localPort, expiryPeer) == ResultStatus::ok);
}


// RFC 9293 section 3.10.7.4: a second FIN at RCV.NXT, after the peer's FIN was taken, is acceptable, and it gets the ACK of the entry with RCV.NXT
// unchanged. It does not move the time of the entry, which keeps the 2 MSL from the FIN taken at 1000 ms, so the entry is gone at 3000 ms.
void SecondFinGetsTheAckWithoutMoreTime() {
	simulatedNowMs = expiryStartMs;
	SimulatedLink link(macA);
	ExpiryHost host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	uint16 localPort = 0U;
	uint32 localSequence = 0U;
	uint32 peerNext = 0U;
	OpenAndCloseFirst(host, link, localPort, localSequence, peerNext);
	VHAL_CHECK(Deliver(link, PeerFrame(expiryPeer, macB, macA, addressA, localPort, peerNext, localSequence + 2U, static_cast<uint8>(tcpFin | tcpAck), 4096U)));
	host.Poll();

	simulatedNowMs = 1500U;
	std::size_t before = link.SentCount();
	VHAL_CHECK(Deliver(link, PeerFrame(expiryPeer, macB, macA, addressA, localPort, peerNext + 1U, localSequence + 2U, static_cast<uint8>(tcpFin | tcpAck), 4096U)));
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), before + 1U);
	std::size_t answer = LastSentTcpIndex(link);
	VHAL_CHECK_EQ(SentFlags(link, answer), tcpAck);
	VHAL_CHECK_EQ(SentAcknowledgment(link, answer), peerNext + 1U);

	simulatedNowMs = expiryStartMs + expiryLifetimeMs;
	VHAL_CHECK(ConnectWithPort(host, localPort, expiryPeer) == ResultStatus::ok);
}


// The entries that the table still holds after their time: a poll removes them (RunTcpOutput runs Expire at each poll), so the table is empty
// once the lifetime has passed and a poll has run, without any lookup of the four-tuple.
void PollRemovesTheExpiredEntries() {
	simulatedNowMs = expiryStartMs;
	SimulatedLink link(macA);
	ExpiryHost host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	uint16 localPort = 0U;
	uint32 localSequence = 0U;
	uint32 peerNext = 0U;
	OpenAndCloseFirst(host, link, localPort, localSequence, peerNext);
	VHAL_CHECK(ConnectWithPort(host, localPort, expiryPeer) == ResultStatus::addressAlreadyInUse);

	simulatedNowMs = expiryStartMs + expiryLifetimeMs;
	host.Poll();
	for (const TcpIp::TcpTimeWaitEntry& entry : TcpIp::TcpMemoryTestAccess::TimeWaitEntries(host)) {
		VHAL_CHECK(!entry.used);
	}
}


}


int main() {
	SecondFinGetsTheAckWithoutMoreTime();
	PollRemovesTheExpiredEntries();
	FinTakenStartsTheTwoMslAgain();
	EntryAnswersOneMillisecondBeforeItsTime();
	EntryDoesNotAnswerAtItsTimeWithoutAPoll();
	return VhalCheck::Finish("TestInterfaceTcpTimeWaitExpiry");
}
