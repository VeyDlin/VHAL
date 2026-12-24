#include "TcpInterfaceTestSupport.h"
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Protocols/Network/TcpIp/TcpSegment.h>
#include <Protocols/Network/TcpIp/TcpSequence.h>
#include <Protocols/Network/TcpIp/TcpSocket.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <cstddef>
#include <cstdio>
#include <span>
#include <string_view>


// The TIME-WAIT table (TcpTimeWait()) against RFC 9293 section 3.10.7.4, one segment at a time, in both kinds of entry. A FIN-WAIT-2 entry is a
// connection that we closed and whose handle we let go after the peer acknowledged our FIN: it waits for the peer's FIN. A TIME-WAIT entry is one
// whose peer FIN we had taken before the handle was let go. Each case is a fresh interface, a scripted peer and one segment. The test checks the
// one reply (none, an ACK with its sequence and acknowledgment, or a RST) and whether the entry is still there, asked by a ConnectTcp to the
// entry's local port: it is refused with addressAlreadyInUse while the entry holds the four-tuple.
//
// The expectations are those of RFC 9293 section 3.10.7.4 with the table's own rules where the RFC leaves a choice: a bare segment is never
// answered (settled), a repeated FIN does not restart the entry, and new text draws a RST, since the application has let the connection go.
using namespace InterfaceTest;


inline constexpr uint32 matrixPeerIsn = 20480U;
inline constexpr uint16 matrixListenedPort = 7001U;
inline constexpr Endpoint matrixPeer{ addressB, peerPort };
// A second peer with its own address and MAC, for a connection that must send its ARP request first (OpenScripted expects one).
inline constexpr Ipv4Address otherAddress(192, 168, 1, 3);
inline constexpr MacAddress otherMac{ { 0x02, 0x00, 0x00, 0x00, 0x00, 0x0C } };


inline constexpr auto BuildMatrixPlain() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(2U).Statistics();
}


inline constexpr auto BuildMatrixListener() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(2U).TcpListeners(1U);
}


inline constexpr auto BuildMatrixOneSlotListener() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(1U).TcpListeners(1U);
}


using MatrixPlain = TcpIp::Interface<&BuildMatrixPlain>;
using MatrixListener = TcpIp::Interface<&BuildMatrixListener>;
using MatrixOneSlotListener = TcpIp::Interface<&BuildMatrixOneSlotListener>;


// The kind of entry under test.
enum class MatrixKind : uint8 {
	finWait2Released,
	timeWaitReleased,
};


// The segment under test. finAgain is a FIN with the number of the peer's FIN, after that FIN was taken.
enum class MatrixCase : uint8 {
	oldText,
	newText,
	newTextWithFin,
	finAtReceiveNext,
	finAgain,
	rstExact,
	rstInWindow,
	rstOutside,
	synOlder,
	synInWindow,
	synInWindowWithAck,
	bareAckOfOurFin,
	bareAckBeyond,
	oldTextAckBeyond,
};


enum class MatrixReply : uint8 {
	none,
	ack,
	reset,
};


// What the table must answer: the reply, the acknowledgment number of an ACK (its sequence is our SND.NXT), and whether the entry stays.
struct MatrixExpectation {
	MatrixReply reply;
	uint32 acknowledgment;
	bool entryStays;
};


// The frames that the link sent since index from: how many carry TCP, and the last one's fields.
struct MatrixAnswer {
	std::size_t frames = 0U;
	uint8 flags = 0U;
	uint32 sequence = 0U;
	uint32 acknowledgment = 0U;
};


static MatrixAnswer AnswerSince(const SimulatedLink& link, std::size_t from) {
	MatrixAnswer answer;
	for (std::size_t index = from; index < link.SentCount(); index++) {
		if (SentIsTcp(link, index)) {
			answer.frames++;
			answer.flags = SentFlags(link, index);
			answer.sequence = SentSequence(link, index);
			answer.acknowledgment = SentAcknowledgment(link, index);
		}
	}

	return answer;
}


// A segment of the peer to our port, with the given fields and text.
static TestFrame MatrixSegment(uint16 localPort, uint32 sequence, uint32 acknowledgment, uint8 flags, std::string_view text) {
	TcpIp::TcpSegment segment = MakeSegment(matrixPeer.port, localPort, sequence, acknowledgment, flags, 4096U);
	segment.data = std::span<const uint8>(reinterpret_cast<const uint8 *>(text.data()), text.size());
	return PeerSegment(macB, macA, matrixPeer.address, addressA, segment, 0x0600U);
}


// Delivers a frame of the peer and polls the host.
template <typename HostType>
static void Settle(HostType& host, SimulatedLink& link, const TestFrame& frame) {
	VHAL_CHECK(Deliver(link, frame));
	host.Poll();
}


// True while the table holds an entry for the four-tuple of localPort and the matrix peer: a ConnectTcp with that port is refused with
// addressAlreadyInUse. When it is not refused, the connection it opened is let go at once, which sends nothing in SYN-SENT.
template <typename HostType>
static bool EntryHeld(HostType& host, uint16 localPort) {
	TcpIp::TcpSocketSettings settings;
	settings.localPort = localPort;
	Result<TcpIp::TcpSocket> opened = host.ConnectTcp(matrixPeer, settings);
	if (opened.IsErr()) {
		return opened.Error() == ResultStatus::addressAlreadyInUse;
	}

	static_cast<void>(host.CloseTcp(opened.Value()));
	return false;
}


// Closes a connection of ours to the peer and lets its handle go once the peer has acknowledged our FIN: the FIN-WAIT-2 entry. The connection
// takes localPort when it is not zero. Out: our SND.NXT, which is our FIN's number plus one.
template <typename HostType>
static uint32 ReleasedFinWait2(HostType& host, SimulatedLink& link, uint16 wantedPort, uint16& localPort) {
	TcpIp::TcpSocketSettings settings;
	settings.localPort = wantedPort;
	uint32 localSequence = 0U;
	TcpIp::TcpSocket socket = OpenScripted(host, link, matrixPeer, macB, matrixPeerIsn, 4096U, 1460U, settings, localPort, localSequence);
	VHAL_CHECK(socket.IsValid());
	VHAL_CHECK_EQ(host.CloseTcp(socket), ResultStatus::ok);
	VHAL_CHECK_EQ(SentFlags(link, LastSentTcpIndex(link)), static_cast<uint8>(tcpFin | tcpAck));
	Settle(host, link, PeerFrame(matrixPeer, macB, macA, addressA, localPort, matrixPeerIsn + 1U, localSequence + 2U, tcpAck, 4096U));
	return localSequence + 2U;
}


// Closes a connection of ours to the peer while its handle is held, after the peer's FIN came: the TIME-WAIT entry, once the handle is let go.
// Out: our SND.NXT.
template <typename HostType>
static uint32 HeldTimeWait(HostType& host, SimulatedLink& link, uint16 wantedPort, uint16& localPort) {
	TcpIp::TcpSocketSettings settings;
	settings.localPort = wantedPort;
	uint32 localSequence = 0U;
	TcpIp::TcpSocket socket = OpenScripted(host, link, matrixPeer, macB, matrixPeerIsn, 4096U, 1460U, settings, localPort, localSequence);
	VHAL_CHECK(socket.IsValid());
	VHAL_CHECK_EQ(host.ShutdownTcp(socket), ResultStatus::ok);
	VHAL_CHECK_EQ(SentFlags(link, LastSentTcpIndex(link)), static_cast<uint8>(tcpFin | tcpAck));
	Settle(host, link, PeerFrame(matrixPeer, macB, macA, addressA, localPort, matrixPeerIsn + 1U, localSequence + 2U, tcpAck, 4096U));
	Settle(host, link, PeerFrame(matrixPeer, macB, macA, addressA, localPort, matrixPeerIsn + 1U, localSequence + 2U, static_cast<uint8>(tcpFin | tcpAck), 4096U));
	VHAL_CHECK_EQ(SentFlags(link, LastSentTcpIndex(link)), tcpAck);
	VHAL_CHECK_EQ(host.CloseTcp(socket), ResultStatus::ok);
	return localSequence + 2U;
}


// The expected answer of the table for the case, with receiveNext (RCV.NXT of the entry) and ourNext (SND.NXT).
static MatrixExpectation ExpectedFor(MatrixCase scenario, uint32 receiveNext) {
	switch (scenario) {
		case MatrixCase::oldText:
			return { MatrixReply::ack, receiveNext, true };
		case MatrixCase::newText:
			return { MatrixReply::reset, 0U, false };
		case MatrixCase::newTextWithFin:
			return { MatrixReply::reset, 0U, false };
		case MatrixCase::finAtReceiveNext:
			return { MatrixReply::ack, matrixPeerIsn + 2U, true };
		case MatrixCase::finAgain:
			return { MatrixReply::ack, matrixPeerIsn + 2U, true };
		case MatrixCase::rstExact:
			return { MatrixReply::none, 0U, false };
		case MatrixCase::rstInWindow:
			return { MatrixReply::ack, receiveNext, true };
		case MatrixCase::rstOutside:
			return { MatrixReply::none, 0U, true };
		case MatrixCase::synOlder:
			return { MatrixReply::ack, receiveNext, true };
		case MatrixCase::synInWindow:
			return { MatrixReply::ack, receiveNext, true };
		case MatrixCase::synInWindowWithAck:
			return { MatrixReply::ack, receiveNext, true };
		case MatrixCase::bareAckOfOurFin:
			return { MatrixReply::none, 0U, true };
		case MatrixCase::bareAckBeyond:
			return { MatrixReply::none, 0U, true };
		case MatrixCase::oldTextAckBeyond:
			return { MatrixReply::ack, receiveNext, true };
	}

	return { MatrixReply::none, 0U, true };
}


// Runs one case: builds the entry, sends the segment, and checks the reply and the entry.
static void RunMatrixCase(MatrixKind kind, MatrixCase scenario, const char* label) {
	std::printf("%s\n", label);
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	MatrixPlain host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	uint16 localPort = 0U;
	uint32 ourNext = 0U;
	uint32 receiveNext = 0U;
	if (kind == MatrixKind::finWait2Released) {
		ourNext = ReleasedFinWait2(host, link, 0U, localPort);
		receiveNext = matrixPeerIsn + 1U;
		if (scenario == MatrixCase::finAgain) {
			Settle(host, link, MatrixSegment(localPort, matrixPeerIsn + 1U, ourNext, static_cast<uint8>(tcpFin | tcpAck), std::string_view()));
			receiveNext = matrixPeerIsn + 2U;
		}
	} else {
		ourNext = HeldTimeWait(host, link, 0U, localPort);
		receiveNext = matrixPeerIsn + 2U;
	}

	TestFrame segment;
	switch (scenario) {
		case MatrixCase::oldText:
			segment = MatrixSegment(localPort, receiveNext - 4U, ourNext, tcpAck, "abcd");
			break;
		case MatrixCase::newText:
			segment = MatrixSegment(localPort, receiveNext, ourNext, tcpAck, "abc");
			break;
		case MatrixCase::newTextWithFin:
			segment = MatrixSegment(localPort, receiveNext, ourNext, static_cast<uint8>(tcpFin | tcpAck), "abc");
			break;
		case MatrixCase::finAtReceiveNext:
			segment = MatrixSegment(localPort, receiveNext, ourNext, static_cast<uint8>(tcpFin | tcpAck), std::string_view());
			break;
		case MatrixCase::finAgain:
			segment = MatrixSegment(localPort, matrixPeerIsn + 1U, ourNext, static_cast<uint8>(tcpFin | tcpAck), std::string_view());
			break;
		case MatrixCase::rstExact:
			segment = MatrixSegment(localPort, receiveNext, 0U, tcpRst, std::string_view());
			break;
		case MatrixCase::rstInWindow:
			segment = MatrixSegment(localPort, receiveNext + 5U, 0U, tcpRst, std::string_view());
			break;
		case MatrixCase::rstOutside:
			segment = MatrixSegment(localPort, receiveNext + 5000U, 0U, tcpRst, std::string_view());
			break;
		case MatrixCase::synOlder:
			segment = MatrixSegment(localPort, receiveNext - 10U, 0U, tcpSyn, std::string_view());
			break;
		case MatrixCase::synInWindow:
			segment = MatrixSegment(localPort, receiveNext + 100U, 0U, tcpSyn, std::string_view());
			break;
		case MatrixCase::synInWindowWithAck:
			segment = MatrixSegment(localPort, receiveNext + 100U, ourNext, static_cast<uint8>(tcpSyn | tcpAck), std::string_view());
			break;
		case MatrixCase::bareAckOfOurFin:
			segment = MatrixSegment(localPort, receiveNext, ourNext, tcpAck, std::string_view());
			break;
		case MatrixCase::bareAckBeyond:
			segment = MatrixSegment(localPort, receiveNext, ourNext + 100U, tcpAck, std::string_view());
			break;
		case MatrixCase::oldTextAckBeyond:
			segment = MatrixSegment(localPort, receiveNext - 4U, ourNext + 100U, tcpAck, "abcd");
			break;
	}

	MatrixExpectation expected = ExpectedFor(scenario, receiveNext);
	std::size_t from = link.SentCount();
	Settle(host, link, segment);
	MatrixAnswer answer = AnswerSince(link, from);
	if (expected.reply == MatrixReply::none) {
		VHAL_CHECK_EQ(answer.frames, 0U);
	} else if (expected.reply == MatrixReply::ack) {
		VHAL_CHECK_EQ(answer.frames, 1U);
		VHAL_CHECK_EQ(answer.flags, tcpAck);
		VHAL_CHECK_EQ(answer.sequence, ourNext);
		VHAL_CHECK_EQ(answer.acknowledgment, expected.acknowledgment);
	} else {
		VHAL_CHECK_EQ(answer.frames, 1U);
		VHAL_CHECK((answer.flags & tcpRst) != 0U);
	}

	VHAL_CHECK_EQ(EntryHeld(host, localPort), expected.entryStays);
}


// The FIN-WAIT-2 entry and the TIME-WAIT entry, each with every segment of the table's list.
static void FinWait2EntryAnswersEachSegment() {
	RunMatrixCase(MatrixKind::finWait2Released, MatrixCase::oldText, "fin-wait-2 old text");
	RunMatrixCase(MatrixKind::finWait2Released, MatrixCase::newText, "fin-wait-2 new text");
	RunMatrixCase(MatrixKind::finWait2Released, MatrixCase::newTextWithFin, "fin-wait-2 new text with FIN");
	RunMatrixCase(MatrixKind::finWait2Released, MatrixCase::finAtReceiveNext, "fin-wait-2 FIN at RCV.NXT");
	RunMatrixCase(MatrixKind::finWait2Released, MatrixCase::finAgain, "fin-wait-2 FIN again");
	RunMatrixCase(MatrixKind::finWait2Released, MatrixCase::rstExact, "fin-wait-2 RST exact");
	RunMatrixCase(MatrixKind::finWait2Released, MatrixCase::rstInWindow, "fin-wait-2 RST in window");
	RunMatrixCase(MatrixKind::finWait2Released, MatrixCase::rstOutside, "fin-wait-2 RST outside");
	RunMatrixCase(MatrixKind::finWait2Released, MatrixCase::synOlder, "fin-wait-2 SYN older");
	RunMatrixCase(MatrixKind::finWait2Released, MatrixCase::synInWindow, "fin-wait-2 SYN in window");
	RunMatrixCase(MatrixKind::finWait2Released, MatrixCase::synInWindowWithAck, "fin-wait-2 SYN,ACK in window");
	RunMatrixCase(MatrixKind::finWait2Released, MatrixCase::bareAckOfOurFin, "fin-wait-2 bare ACK of our FIN");
	RunMatrixCase(MatrixKind::finWait2Released, MatrixCase::bareAckBeyond, "fin-wait-2 bare ACK beyond SND.NXT");
	RunMatrixCase(MatrixKind::finWait2Released, MatrixCase::oldTextAckBeyond, "fin-wait-2 old text, ACK beyond SND.NXT");
}


static void TimeWaitEntryAnswersEachSegment() {
	RunMatrixCase(MatrixKind::timeWaitReleased, MatrixCase::oldText, "time-wait old text");
	RunMatrixCase(MatrixKind::timeWaitReleased, MatrixCase::newText, "time-wait new text");
	RunMatrixCase(MatrixKind::timeWaitReleased, MatrixCase::newTextWithFin, "time-wait new text with FIN");
	RunMatrixCase(MatrixKind::timeWaitReleased, MatrixCase::finAgain, "time-wait FIN again");
	RunMatrixCase(MatrixKind::timeWaitReleased, MatrixCase::rstExact, "time-wait RST exact");
	RunMatrixCase(MatrixKind::timeWaitReleased, MatrixCase::rstInWindow, "time-wait RST in window");
	RunMatrixCase(MatrixKind::timeWaitReleased, MatrixCase::rstOutside, "time-wait RST outside");
	RunMatrixCase(MatrixKind::timeWaitReleased, MatrixCase::synOlder, "time-wait SYN older");
	RunMatrixCase(MatrixKind::timeWaitReleased, MatrixCase::synInWindow, "time-wait SYN in window");
	RunMatrixCase(MatrixKind::timeWaitReleased, MatrixCase::synInWindowWithAck, "time-wait SYN,ACK in window");
	RunMatrixCase(MatrixKind::timeWaitReleased, MatrixCase::bareAckOfOurFin, "time-wait bare ACK of our FIN");
	RunMatrixCase(MatrixKind::timeWaitReleased, MatrixCase::bareAckBeyond, "time-wait bare ACK beyond SND.NXT");
	RunMatrixCase(MatrixKind::timeWaitReleased, MatrixCase::oldTextAckBeyond, "time-wait old text, ACK beyond SND.NXT");
}


// A SYN that reopens the pair (RFC 6191): with a listener on the entry's port and a free slot, the SYN is answered with a SYN,ACK whose number
// lies after our old SND.NXT, the entry is removed, and the connection is accepted.
static void ReopenWithListenerAndFreeSlot() {
	std::printf("reopen with listener and free slot\n");
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	MatrixListener host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	Result<TcpIp::TcpListener> listener = host.ListenTcp(matrixListenedPort);
	VHAL_CHECK(listener.IsOk());
	uint16 localPort = 0U;
	uint32 ourNext = HeldTimeWait(host, link, matrixListenedPort, localPort);
	VHAL_CHECK_EQ(localPort, matrixListenedPort);
	VHAL_CHECK(EntryHeld(host, matrixListenedPort));

	std::size_t from = link.SentCount();
	const uint32 peerNewIsn = 100000U;
	Settle(host, link, PeerFrame(matrixPeer, macB, macA, addressA, matrixListenedPort, peerNewIsn, 0U, tcpSyn, 4096U));
	MatrixAnswer answer = AnswerSince(link, from);
	VHAL_CHECK_EQ(answer.frames, 1U);
	VHAL_CHECK_EQ(answer.flags, static_cast<uint8>(tcpSyn | tcpAck));
	VHAL_CHECK_EQ(answer.acknowledgment, peerNewIsn + 1U);
	VHAL_CHECK(TcpIp::TcpSequence::Before(ourNext, SentSequence(link, LastSentTcpIndex(link))));

	Settle(host, link, PeerFrame(matrixPeer, macB, macA, addressA, matrixListenedPort, peerNewIsn + 1U, SentSequence(link, LastSentTcpIndex(link)) + 1U, tcpAck, 4096U));
	Result<TcpIp::TcpSocket> accepted = host.AcceptTcp(listener.Value());
	VHAL_CHECK(accepted.IsOk());
}


// A SYN for the entry's port with no room (the one slot is held by another connection) is dropped in silence, and the entry stays, so the
// peer's retry finds it again. Once the slot is free, the retry reopens the pair.
static void ReopenWithListenerAndNoSlot() {
	std::printf("reopen with listener and no slot\n");
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	MatrixOneSlotListener host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	Result<TcpIp::TcpListener> listener = host.ListenTcp(matrixListenedPort);
	VHAL_CHECK(listener.IsOk());
	uint16 entryPort = 0U;
	static_cast<void>(HeldTimeWait(host, link, matrixListenedPort, entryPort));

	const TcpIp::TcpSocketSettings settings{};
	uint16 otherPort = 0U;
	uint32 otherSequence = 0U;
	const Endpoint other{ otherAddress, 40001U };
	TcpIp::TcpSocket held = OpenScripted(host, link, other, otherMac, 3000U, 4096U, 1460U, settings, otherPort, otherSequence);
	VHAL_CHECK(held.IsValid());

	std::size_t from = link.SentCount();
	Settle(host, link, PeerFrame(matrixPeer, macB, macA, addressA, matrixListenedPort, 100000U, 0U, tcpSyn, 4096U));
	VHAL_CHECK_EQ(AnswerSince(link, from).frames, 0U);

	VHAL_CHECK_EQ(host.AbortTcp(held), ResultStatus::ok);
	VHAL_CHECK(EntryHeld(host, matrixListenedPort));

	from = link.SentCount();
	Settle(host, link, PeerFrame(matrixPeer, macB, macA, addressA, matrixListenedPort, 100000U, 0U, tcpSyn, 4096U));
	MatrixAnswer answer = AnswerSince(link, from);
	VHAL_CHECK_EQ(answer.frames, 1U);
	VHAL_CHECK_EQ(answer.flags, static_cast<uint8>(tcpSyn | tcpAck));
}


// A SYN to the entry's pair with no listener on the port is answered as any segment of the entry: an older SYN with an ACK.
static void ReopenWithoutListenerIsAnswered() {
	std::printf("reopen without listener\n");
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	MatrixPlain host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	uint16 localPort = 0U;
	uint32 ourNext = ReleasedFinWait2(host, link, matrixListenedPort, localPort);
	std::size_t from = link.SentCount();
	Settle(host, link, PeerFrame(matrixPeer, macB, macA, addressA, matrixListenedPort, 100000U, 0U, tcpSyn, 4096U));
	MatrixAnswer answer = AnswerSince(link, from);
	VHAL_CHECK_EQ(answer.frames, 1U);
	VHAL_CHECK_EQ(answer.flags, tcpAck);
	VHAL_CHECK_EQ(answer.sequence, ourNext);
	VHAL_CHECK_EQ(answer.acknowledgment, matrixPeerIsn + 1U);
	VHAL_CHECK(EntryHeld(host, matrixListenedPort));
}


// The same pair opened by us with a given local port: refused with addressAlreadyInUse while the entry is there, and accepted once a RST that
// is exact at RCV.NXT removes the entry.
static void SamePairOpenedByUs() {
	std::printf("same pair opened by us\n");
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	MatrixPlain host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	uint16 localPort = 0U;
	static_cast<void>(ReleasedFinWait2(host, link, matrixListenedPort, localPort));

	TcpIp::TcpSocketSettings settings;
	settings.localPort = matrixListenedPort;
	Result<TcpIp::TcpSocket> refused = host.ConnectTcp(matrixPeer, settings);
	VHAL_CHECK(refused.IsErr());
	VHAL_CHECK_EQ(refused.Error(), ResultStatus::addressAlreadyInUse);

	Settle(host, link, MatrixSegment(matrixListenedPort, matrixPeerIsn + 1U, 0U, tcpRst, std::string_view()));
	Result<TcpIp::TcpSocket> opened = host.ConnectTcp(matrixPeer, settings);
	VHAL_CHECK(opened.IsOk());
	VHAL_CHECK_EQ(host.StatusOf(opened.Value()).Value().localPort, matrixListenedPort);
	VHAL_CHECK_EQ(host.CloseTcp(opened.Value()), ResultStatus::ok);
}


int main() {
	FinWait2EntryAnswersEachSegment();
	TimeWaitEntryAnswersEachSegment();
	ReopenWithListenerAndFreeSlot();
	ReopenWithListenerAndNoSlot();
	ReopenWithoutListenerIsAnswered();
	SamePairOpenedByUs();
	return VhalCheck::Finish("TestTcpTimeWaitMatrix");
}
