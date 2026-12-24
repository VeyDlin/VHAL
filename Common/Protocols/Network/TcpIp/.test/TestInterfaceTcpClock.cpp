#include "TcpInterfaceTestSupport.h"
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/TcpSocket.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <span>


// The clock of this file moves by one millisecond at every reading. A board reads its clock several times in one Poll(), once for the frames and
// again where a connection takes a time, so a connection that is given a time read earlier than one it has already stored sees that time go
// back. The tests check states, errors, bytes and the times at which the connections end or send, with that clock. Each time is a reading of the
// clock, and the test bounds it by the readings before and after the call that made it: the value read first lies before the event, the value
// read last after it.
using namespace InterfaceTest;


inline uint32 tickingNowMs = 0U;


inline uint32 TickingNowMs() {
	tickingNowMs++;
	return tickingNowMs;
}


inline constexpr auto BuildTickingTcp() {
	return TcpIp::InterfaceBuilder().Clock<&TickingNowMs>().Random<&TcpTestRandom>().Tcp(1U).TcpTimeWait(0U);
}


using TickingInterface = TcpIp::Interface<&BuildTickingTcp>;


// The ports of the two hosts of the pair tests, and the port of a connect that no peer answers.
inline constexpr uint16 pairPortA = 5101U;
inline constexpr uint16 pairPortB = 5102U;
inline constexpr uint16 unansweredPort = 5199U;


// The handshake of a scripted peer, as OpenScripted does it, with the clock read before and after the poll that takes the SYN,ACK. The
// arrival of the SYN,ACK lies between the two readings. sentBeforeArrival is the number of frames the link had sent before that poll.
struct Opened {
	TcpIp::TcpSocket socket;
	uint16 localPort = 0U;
	uint32 localSequence = 0U;
	uint32 arrivalBefore = 0U;
	uint32 arrivalAfter = 0U;
	std::size_t sentBeforeArrival = 0U;
};


// The data of a scripted peer's stream that the link has sent: the bytes by their place, the highest place reached, and the frames read so far.
template <std::size_t Size>
struct SentStream {
	std::array<uint8, Size> bytes{};
	std::size_t highest = 0U;
	std::size_t dataFrames = 0U;
	std::size_t read = 0U;
};


// Opens a connection of host to remote with the handshake of a scripted peer. The peer's SYN,ACK carries the given window and sequence number,
// and no MSS option, so the segment size is 536.
inline Opened OpenPeer(TickingInterface& host, SimulatedLink& link, Endpoint remote, MacAddress peerMac, uint32 peerSequence, uint16 peerWindow, const TcpIp::TcpSocketSettings& settings) {
	Opened opened;
	std::size_t before = link.SentCount();
	Result<TcpIp::TcpSocket> handle = host.ConnectTcp(remote, settings);
	VHAL_CHECK(handle.IsOk());
	if (handle.IsErr()) {
		return opened;
	}

	std::array<uint8, 60> reply = ArpReplyFrame(peerMac, remote.address, link.GetMacAddress(), host.GetAddress());
	static_cast<void>(link.Inject(reply));
	host.Poll();
	std::size_t syn = before + 1U;
	VHAL_CHECK(SentIsTcp(link, syn));
	opened.localPort = SentSourcePort(link, syn);
	opened.localSequence = SentSequence(link, syn);
	opened.socket = handle.Value();

	TcpIp::TcpSegment synAck = MakeSegment(remote.port, opened.localPort, peerSequence, opened.localSequence + 1U, static_cast<uint8>(tcpSyn | tcpAck), peerWindow);
	TestFrame frame = PeerSegment(peerMac, link.GetMacAddress(), remote.address, host.GetAddress(), synAck, 0x0300U);
	VHAL_CHECK(Deliver(link, frame));
	opened.sentBeforeArrival = link.SentCount();
	opened.arrivalBefore = tickingNowMs;
	host.Poll();
	opened.arrivalAfter = tickingNowMs;
	return opened;
}


// A segment of the peer to our connection on the given ports, as a frame from peerMac.
inline TestFrame FromPeer(MacAddress peerMac, Ipv4Address peerAddress, Ipv4Address ownAddress, const TcpIp::TcpSegment& segment, uint16 identification) {
	return PeerSegment(peerMac, macA, peerAddress, ownAddress, segment, identification);
}


// Reads the frames that the link sent since the last call. The TCP frames with data are copied to their place in the stream, which starts at
// base. A frame is taken from the log only if the log still holds it.
template <std::size_t Size>
inline void ReadSentStream(const SimulatedLink& link, uint32 base, SentStream<Size>& stream) {
	VHAL_CHECK(link.SentCount() - stream.read <= SimulatedLink::logDepth);
	for (std::size_t index = stream.read; index < link.SentCount(); index++) {
		if (!SentIsTcp(link, index)) {
			continue;
		}

		std::span<const uint8> frame = link.SentFrame(index);
		std::size_t tcpHeader = static_cast<std::size_t>(frame[46] >> 4U) * 4U;
		std::size_t total = ReadBe16(frame, 16U);
		std::size_t length = total - 20U - tcpHeader;
		if (length == 0U) {
			continue;
		}

		std::size_t offset = static_cast<std::size_t>(SentSequence(link, index) - base);
		VHAL_CHECK(offset + length <= Size);
		if (offset + length > Size) {
			continue;
		}

		for (std::size_t position = 0U; position < length; position++) {
			stream.bytes[offset + position] = frame[34U + tcpHeader + position];
		}

		stream.dataFrames++;
		stream.highest = std::max(stream.highest, offset + length);
	}

	stream.read = link.SentCount();
}


// True when the frame at index is a keep-alive of RFC 1122 section 4.2.3.6: no data, and the sequence number is one less than the next one
// the connection sends, which is the initial sequence number of our SYN, since the SYN takes one place.
inline bool IsKeepAlive(const SimulatedLink& link, std::size_t index, uint32 initialSequence) {
	std::span<const uint8> frame = link.SentFrame(index);
	std::size_t tcpHeader = static_cast<std::size_t>(frame[46] >> 4U) * 4U;
	std::size_t total = ReadBe16(frame, 16U);
	return total - 20U - tcpHeader == 0U && SentSequence(link, index) == initialSequence;
}


// One round of two hosts on one wire: each one polls twice, so a frame that the other answers is taken in the same round.
inline void Round(TickingInterface& first, TickingInterface& second) {
	first.Poll();
	second.Poll();
	first.Poll();
	second.Poll();
}


// Opens two hosts to each other with their own ports, a simultaneous open (RFC 9293 section 3.5, figure 7), and runs rounds until both are
// established.
inline void OpenPairOfHosts(SimulatedLink& linkA, SimulatedLink& linkB, TickingInterface& a, TickingInterface& b, TcpIp::TcpSocket& socketA, TcpIp::TcpSocket& socketB) {
	SimulatedLink::Connect(linkA, linkB);
	VHAL_CHECK_EQ(a.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	VHAL_CHECK_EQ(b.SetAddress(addressB, netmask24, noAddress), ResultStatus::ok);

	TcpIp::TcpSocketSettings settingsA;
	settingsA.localPort = pairPortA;
	TcpIp::TcpSocketSettings settingsB;
	settingsB.localPort = pairPortB;
	Result<TcpIp::TcpSocket> openedA = a.ConnectTcp(Endpoint{ addressB, pairPortB }, settingsA);
	Result<TcpIp::TcpSocket> openedB = b.ConnectTcp(Endpoint{ addressA, pairPortA }, settingsB);
	VHAL_CHECK(openedA.IsOk());
	VHAL_CHECK(openedB.IsOk());
	if (openedA.IsErr() || openedB.IsErr()) {
		return;
	}

	socketA = openedA.Value();
	socketB = openedB.Value();
	for (std::size_t round = 0U; round < 6U; round++) {
		Round(a, b);
	}

	Result<TcpIp::TcpStatus> statusA = a.StatusOf(socketA);
	Result<TcpIp::TcpStatus> statusB = b.StatusOf(socketB);
	VHAL_CHECK(statusA.IsOk());
	VHAL_CHECK(statusB.IsOk());
	if (statusA.IsOk() && statusB.IsOk()) {
		VHAL_CHECK(statusA.Value().state == TcpIp::TcpState::established);
		VHAL_CHECK(statusB.Value().state == TcpIp::TcpState::established);
	}
}


// The opening, and a transfer of 3000 bytes one way and 2000 the other, through rings of 2048 bytes, with rounds of both hosts. Each direction
// arrives whole, in order, and both connections are still established at the end.
static void OpeningAndTransferBothWays() {
	tickingNowMs = 1000U;
	SimulatedLink linkA(macA);
	SimulatedLink linkB(macB);
	TickingInterface a(linkA);
	TickingInterface b(linkB);
	TcpIp::TcpSocket socketA;
	TcpIp::TcpSocket socketB;
	OpenPairOfHosts(linkA, linkB, a, b, socketA, socketB);

	constexpr std::size_t fromASize = 3000U;
	constexpr std::size_t fromBSize = 2000U;
	std::array<uint8, fromASize> sourceA{};
	std::array<uint8, fromBSize> sourceB{};
	std::array<uint8, fromBSize> atA{};
	std::array<uint8, fromASize> atB{};
	for (std::size_t index = 0U; index < fromASize; index++) {
		sourceA[index] = static_cast<uint8>(index * 7U + 3U);
	}

	for (std::size_t index = 0U; index < fromBSize; index++) {
		sourceB[index] = static_cast<uint8>(index * 13U + 101U);
	}

	std::size_t acceptedA = 0U;
	std::size_t acceptedB = 0U;
	std::size_t takenA = 0U;
	std::size_t takenB = 0U;
	for (std::size_t step = 0U; step < 4000U && (takenA < fromBSize || takenB < fromASize); step++) {
		if (acceptedA < fromASize) {
			Result<uint32> accepted = a.SendTcp(socketA, std::span<const uint8>(sourceA.data() + acceptedA, fromASize - acceptedA));
			if (accepted.IsOk()) {
				acceptedA += accepted.Value();
			}
		}

		if (acceptedB < fromBSize) {
			Result<uint32> accepted = b.SendTcp(socketB, std::span<const uint8>(sourceB.data() + acceptedB, fromBSize - acceptedB));
			if (accepted.IsOk()) {
				acceptedB += accepted.Value();
			}
		}

		Round(a, b);
		std::array<uint8, 512> chunk{};
		Result<uint32> gotA = a.ReceiveTcp(socketA, chunk);
		if (gotA.IsOk()) {
			std::copy(chunk.begin(), chunk.begin() + gotA.Value(), atA.begin() + static_cast<std::ptrdiff_t>(takenA));
			takenA += gotA.Value();
		}

		Result<uint32> gotB = b.ReceiveTcp(socketB, chunk);
		if (gotB.IsOk()) {
			std::copy(chunk.begin(), chunk.begin() + gotB.Value(), atB.begin() + static_cast<std::ptrdiff_t>(takenB));
			takenB += gotB.Value();
		}
	}

	VHAL_CHECK_EQ(takenA, fromBSize);
	VHAL_CHECK_EQ(takenB, fromASize);
	VHAL_CHECK(atA == sourceB);
	VHAL_CHECK(atB == sourceA);
	Result<TcpIp::TcpStatus> statusA = a.StatusOf(socketA);
	Result<TcpIp::TcpStatus> statusB = b.StatusOf(socketB);
	VHAL_CHECK(statusA.IsOk());
	VHAL_CHECK(statusB.IsOk());
	if (statusA.IsOk() && statusB.IsOk()) {
		VHAL_CHECK(statusA.Value().state == TcpIp::TcpState::established);
		VHAL_CHECK(statusB.Value().state == TcpIp::TcpState::established);
		VHAL_CHECK(statusA.Value().error == ResultStatus::ok);
		VHAL_CHECK(statusB.Value().error == ResultStatus::ok);
	}
}


// A peer with a window of zero: nothing is sent, the probe of one byte goes out after the initial time-out of 1000 ms, and not before it. When
// the peer opens its window the 300 bytes arrive whole, and the peer's ACK ends the transfer with the connection still established.
static void ZeroWindowAndItsOpening() {
	tickingNowMs = 1000U;
	SimulatedLink link(macA);
	TickingInterface host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	Opened opened = OpenPeer(host, link, Endpoint{ addressB, peerPort }, macB, 20000U, 0U, TcpIp::TcpSocketSettings{});
	if (opened.socket.IsValid() == false) {
		return;
	}

	constexpr std::size_t textSize = 300U;
	std::array<uint8, textSize> text{};
	for (std::size_t index = 0U; index < textSize; index++) {
		text[index] = static_cast<uint8>(index * 5U + 1U);
	}

	Result<uint32> accepted = host.SendTcp(opened.socket, text);
	VHAL_CHECK(accepted.IsOk());
	VHAL_CHECK_EQ(accepted.Value(), textSize);

	uint32 base = opened.localSequence + 1U;
	SentStream<textSize> stream;
	stream.read = opened.sentBeforeArrival;
	std::size_t probes = 0U;
	uint32 probeAfter = 0U;
	for (std::size_t step = 0U; step < 40U && probes == 0U; step++) {
		tickingNowMs += 100U;
		host.Poll();
		probeAfter = tickingNowMs;
		ReadSentStream(link, base, stream);
		probes = stream.dataFrames;
	}

	VHAL_CHECK_EQ(stream.dataFrames, 1U);
	VHAL_CHECK_EQ(stream.highest, 1U);
	VHAL_CHECK(stream.bytes[0] == text[0]);
	VHAL_CHECK(probeAfter > opened.arrivalBefore + 1000U);

	// The peer's answer to the probe takes its byte and opens the window: the ACK covers the byte, so the new data is acknowledged in the poll
	// that takes the ACK, and the give-up time starts from that poll.
	TcpIp::TcpSegment windowOpens = MakeSegment(peerPort, opened.localPort, 20001U, base + 1U, tcpAck, 4096U);
	VHAL_CHECK(Deliver(link, FromPeer(macB, addressB, addressA, windowOpens, 0x0310U)));
	host.Poll();
	for (std::size_t step = 0U; step < 40U && stream.highest < textSize; step++) {
		tickingNowMs += 10U;
		host.Poll();
		ReadSentStream(link, base, stream);
	}

	VHAL_CHECK_EQ(stream.highest, textSize);
	VHAL_CHECK(stream.bytes == text);

	TcpIp::TcpSegment received = MakeSegment(peerPort, opened.localPort, 20001U, base + static_cast<uint32>(textSize), tcpAck, 4096U);
	VHAL_CHECK(Deliver(link, FromPeer(macB, addressB, addressA, received, 0x0311U)));
	host.Poll();
	Result<TcpIp::TcpStatus> status = host.StatusOf(opened.socket);
	VHAL_CHECK(status.IsOk());
	if (status.IsOk()) {
		VHAL_CHECK(status.Value().state == TcpIp::TcpState::established);
		VHAL_CHECK(status.Value().error == ResultStatus::ok);
	}
}


// The connection is idle after the handshake, with keep-alive after 5000 ms. The first keep-alive goes out no earlier than 5000 ms after the
// last arrival, which the clock bounds from below. The peer answers it, and the connection stays established: the next keep-alive comes 5000 ms
// after the answer.
static void KeepAliveWaitsForIdleTimeAndAnsweredProbesDoNotEndIt() {
	tickingNowMs = 1000U;
	SimulatedLink link(macA);
	TickingInterface host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	TcpIp::TcpSocketSettings settings;
	settings.keepAliveMs = 5000U;
	Opened opened = OpenPeer(host, link, Endpoint{ addressB, peerPort }, macB, 20000U, 4096U, settings);
	if (opened.socket.IsValid() == false) {
		return;
	}

	constexpr uint32 keepAliveMs = 5000U;
	uint32 lastArrival = opened.arrivalBefore;
	std::size_t read = opened.sentBeforeArrival;
	std::size_t probes = 0U;
	for (std::size_t step = 0U; step < 400U && probes < 2U; step++) {
		tickingNowMs += 250U;
		host.Poll();
		uint32 after = tickingNowMs;
		for (std::size_t index = read; index < link.SentCount(); index++) {
			if (!SentIsTcp(link, index) || !IsKeepAlive(link, index, opened.localSequence)) {
				continue;
			}

			// The keep-alive is sent at a time after lastArrival + keepAliveMs. The last reading of the poll is at or after that time, and the
			// first reading before the arrival lies before it, so a poll that ends before lastArrival + keepAliveMs cannot have sent it.
			VHAL_CHECK(after > lastArrival + keepAliveMs);
			probes++;
			TcpIp::TcpSegment answer = MakeSegment(peerPort, opened.localPort, 20001U, opened.localSequence + 1U, tcpAck, 4096U);
			lastArrival = tickingNowMs;
			VHAL_CHECK(Deliver(link, FromPeer(macB, addressB, addressA, answer, static_cast<uint16>(0x0320U + probes))));
			host.Poll();
			read = link.SentCount();
			Result<TcpIp::TcpStatus> status = host.StatusOf(opened.socket);
			VHAL_CHECK(status.IsOk());
			if (status.IsOk()) {
				VHAL_CHECK(status.Value().state == TcpIp::TcpState::established);
			}

			break;
		}

		read = link.SentCount();
	}

	VHAL_CHECK_EQ(probes, 2U);
}


// The peer and we close with the rounds of both hosts. The first host closes and its connection goes to TIME-WAIT, the second reads the end of the
// stream and closes too. The second connection's slot is free at once, and the first one's is busy until 2 MSL after its TIME-WAIT began.
static void CloseBothWays(TickingInterface& first, TcpIp::TcpSocket firstSocket, TickingInterface& second, TcpIp::TcpSocket secondSocket) {
	VHAL_CHECK_EQ(first.CloseTcp(firstSocket), ResultStatus::ok);
	for (std::size_t round = 0U; round < 6U; round++) {
		Round(first, second);
	}

	Result<TcpIp::TcpStatus> status = second.StatusOf(secondSocket);
	VHAL_CHECK(status.IsOk());
	if (status.IsOk()) {
		VHAL_CHECK(status.Value().state == TcpIp::TcpState::closeWait);
		VHAL_CHECK(status.Value().peerClosed);
	}

	std::array<uint8, 4> end{};
	Result<uint32> endOfStream = second.ReceiveTcp(secondSocket, end);
	VHAL_CHECK(endOfStream.IsErr());
	if (endOfStream.IsErr()) {
		VHAL_CHECK_EQ(endOfStream.Error(), ResultStatus::connectionClosed);
	}

	VHAL_CHECK_EQ(second.CloseTcp(secondSocket), ResultStatus::ok);
	for (std::size_t round = 0U; round < 6U; round++) {
		Round(first, second);
	}

	Result<TcpIp::TcpSocket> reopened = second.ConnectTcp(Endpoint{ first.GetAddress(), unansweredPort }, TcpIp::TcpSocketSettings{});
	VHAL_CHECK(reopened.IsOk());
}


// The application closes first: the peer reads the end of the stream and closes after it. Our connection is in TIME-WAIT, so the slot is busy
// (checked in TIME-WAIT itself by TimeWaitLastsTwoMsl).
static void CloseFromOurSide() {
	tickingNowMs = 1000U;
	SimulatedLink linkA(macA);
	SimulatedLink linkB(macB);
	TickingInterface a(linkA);
	TickingInterface b(linkB);
	TcpIp::TcpSocket socketA;
	TcpIp::TcpSocket socketB;
	OpenPairOfHosts(linkA, linkB, a, b, socketA, socketB);
	CloseBothWays(a, socketA, b, socketB);
	Result<TcpIp::TcpSocket> againA = a.ConnectTcp(Endpoint{ addressB, unansweredPort }, TcpIp::TcpSocketSettings{});
	VHAL_CHECK(againA.IsErr());
	if (againA.IsErr()) {
		VHAL_CHECK_EQ(againA.Error(), ResultStatus::busy);
	}
}


// The peer closes first: the same two calls with the roles of the hosts turned. Here the second host closes last, so its own slot is busy.
static void CloseFromPeerSide() {
	tickingNowMs = 1000U;
	SimulatedLink linkA(macA);
	SimulatedLink linkB(macB);
	TickingInterface a(linkA);
	TickingInterface b(linkB);
	TcpIp::TcpSocket socketA;
	TcpIp::TcpSocket socketB;
	OpenPairOfHosts(linkA, linkB, a, b, socketA, socketB);
	CloseBothWays(b, socketB, a, socketA);
	Result<TcpIp::TcpSocket> againB = b.ConnectTcp(Endpoint{ addressA, unansweredPort }, TcpIp::TcpSocketSettings{});
	VHAL_CHECK(againB.IsErr());
	if (againB.IsErr()) {
		VHAL_CHECK_EQ(againB.Error(), ResultStatus::busy);
	}
}


// Our close is answered first, and then the peer's FIN arrives: TIME-WAIT begins when that FIN is taken. Its slot is busy at 58 s after that
// moment and free at 62 s, since TIME-WAIT lasts 2 MSL = 60 s. The checks run after a poll, so the timers of the slot have run.
static void TimeWaitLastsTwoMsl() {
	tickingNowMs = 1000U;
	SimulatedLink linkA(macA);
	SimulatedLink linkB(macB);
	TickingInterface a(linkA);
	TickingInterface b(linkB);
	TcpIp::TcpSocket socketA;
	TcpIp::TcpSocket socketB;
	OpenPairOfHosts(linkA, linkB, a, b, socketA, socketB);
	VHAL_CHECK_EQ(a.CloseTcp(socketA), ResultStatus::ok);
	for (std::size_t round = 0U; round < 6U; round++) {
		Round(a, b);
	}

	// Our FIN is acknowledged and the connection waits in FIN-WAIT-2 for the peer's FIN. It would end 2 MSL after its entry, which lies well
	// before the peer's FIN; the wait of 30 s makes sure that a slot which is busy at 58 s after the FIN is in TIME-WAIT and not in FIN-WAIT-2.
	tickingNowMs += 30000U;
	a.Poll();
	std::array<uint8, 4> end{};
	VHAL_CHECK(b.ReceiveTcp(socketB, end).IsErr());
	VHAL_CHECK_EQ(b.CloseTcp(socketB), ResultStatus::ok);

	uint32 before = tickingNowMs;
	a.Poll();
	uint32 after = tickingNowMs;

	tickingNowMs = before + 58000U;
	a.Poll();
	Result<TcpIp::TcpSocket> early = a.ConnectTcp(Endpoint{ addressB, unansweredPort }, TcpIp::TcpSocketSettings{});
	VHAL_CHECK(early.IsErr());
	if (early.IsErr()) {
		VHAL_CHECK_EQ(early.Error(), ResultStatus::busy);
	}

	tickingNowMs = after + 62000U;
	a.Poll();
	Result<TcpIp::TcpSocket> late = a.ConnectTcp(Endpoint{ addressB, unansweredPort }, TcpIp::TcpSocketSettings{});
	VHAL_CHECK(late.IsOk());
}


// A released connection whose FIN is acknowledged, and whose peer sends no FIN, is in FIN-WAIT-2. It closes 2 MSL after the later of its entry
// into that state and the release (the rule of this module, RFC 9293 has none). The ACK is taken at the moment checked here, so the slot is busy
// at 58 s after the poll that took it and free at 62 s after the poll that ended.
static void ReleasedFinWait2EndsAfterTwoMsl() {
	tickingNowMs = 1000U;
	SimulatedLink link(macA);
	TickingInterface host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	Opened opened = OpenPeer(host, link, Endpoint{ addressB, peerPort }, macB, 20000U, 4096U, TcpIp::TcpSocketSettings{});
	if (opened.socket.IsValid() == false) {
		return;
	}

	std::size_t beforeClose = link.SentCount();
	VHAL_CHECK_EQ(host.CloseTcp(opened.socket), ResultStatus::ok);
	VHAL_CHECK(link.SentCount() > beforeClose);
	if (link.SentCount() > beforeClose) {
		VHAL_CHECK((SentFlags(link, link.SentCount() - 1U) & tcpFin) == tcpFin);
	}

	// Our FIN takes the place after the initial sequence number of the SYN: the peer acknowledges it, and sends no FIN.
	TcpIp::TcpSegment acknowledgment = MakeSegment(peerPort, opened.localPort, 20001U, opened.localSequence + 2U, tcpAck, 4096U);
	VHAL_CHECK(Deliver(link, FromPeer(macB, addressB, addressA, acknowledgment, 0x0330U)));
	uint32 before = tickingNowMs;
	host.Poll();
	uint32 after = tickingNowMs;

	tickingNowMs = before + 58000U;
	host.Poll();
	Result<TcpIp::TcpSocket> early = host.ConnectTcp(Endpoint{ addressB, unansweredPort }, TcpIp::TcpSocketSettings{});
	VHAL_CHECK(early.IsErr());
	if (early.IsErr()) {
		VHAL_CHECK_EQ(early.Error(), ResultStatus::busy);
	}

	tickingNowMs = after + 62000U;
	host.Poll();
	Result<TcpIp::TcpSocket> late = host.ConnectTcp(Endpoint{ addressB, unansweredPort }, TcpIp::TcpSocketSettings{});
	VHAL_CHECK(late.IsOk());
}


// The builder of the timing tests below: the simulated clock, a retransmission time-out of at least 500 ms, a lifetime of 1 s (TIME-WAIT lasts
// 2 s), and a give-up time of 5 s.
inline constexpr auto BuildScriptedTimes() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(1U).TcpTimeWait(0U).TcpMinimumRetransmitMs(500U).TcpMaximumSegmentLifetimeMs(1000U).TcpGiveUpMs(5000U);
}


using ScriptedTimesInterface = TcpIp::Interface<&BuildScriptedTimes>;


// The data that waits for its acknowledgment gives up 5000 ms after it started to wait: at 6999 ms the connection is still established, and at
// 7000 ms it fails with connectionTimedOut (RFC 1122 section 4.2.3.5). The builder's give-up time is the one in use, not the default of 100 s.
static void GiveUpTimeIsTheBuilders() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	ScriptedTimesInterface host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	uint16 localPort = 0U;
	uint32 localSequence = 0U;
	TcpIp::TcpSocket socket = OpenScripted(host, link, Endpoint{ addressB, peerPort }, macB, 20480U, 65535U, 0U, TcpIp::TcpSocketSettings{}, localPort, localSequence);
	VHAL_CHECK(socket.IsValid());
	simulatedNowMs = 2000U;
	std::array<uint8, 4> text{ 'a', 'b', 'c', 'd' };
	VHAL_CHECK(host.SendTcp(socket, text).IsOk());
	simulatedNowMs = 6999U;
	host.Poll();
	VHAL_CHECK(host.StatusOf(socket).Value().error == ResultStatus::ok);
	simulatedNowMs = 7000U;
	host.Poll();
	VHAL_CHECK(host.StatusOf(socket).Value().error == ResultStatus::connectionTimedOut);
}


// The retransmission time-out is at least the builder's minimum: after a handshake whose round trip is 0 ms, a segment of data goes again at
// 500 ms and not before, since the minimum of 500 ms is larger than the estimate. The default minimum of 1000 ms would send it at 1000 ms.
static void RetransmissionWaitsForTheBuildersMinimum() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	ScriptedTimesInterface host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	uint16 localPort = 0U;
	uint32 localSequence = 0U;
	TcpIp::TcpSocket socket = OpenScripted(host, link, Endpoint{ addressB, peerPort }, macB, 20480U, 65535U, 0U, TcpIp::TcpSocketSettings{}, localPort, localSequence);
	std::array<uint8, 4> text{ 'a', 'b', 'c', 'd' };
	VHAL_CHECK(host.SendTcp(socket, text).IsOk());
	std::size_t sent = link.SentCount();
	simulatedNowMs = 1499U;
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), sent);
	simulatedNowMs = 1500U;
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), sent + 1U);
	VHAL_CHECK(SentIsTcp(link, sent));
	VHAL_CHECK_EQ(ReadBe16(link.SentFrame(sent), 16U), 44U);
}


// TIME-WAIT lasts 2 MSL with the builder's lifetime of 1 s: the slot is busy 1999 ms after the peer's FIN is taken, and free at 2000 ms. Our
// close is answered, then the peer's FIN is taken and acknowledged at 10000 ms.
static void TimeWaitIsTwiceTheBuildersLifetime() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	ScriptedTimesInterface host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	uint16 localPort = 0U;
	uint32 localSequence = 0U;
	TcpIp::TcpSocket socket = OpenScripted(host, link, Endpoint{ addressB, peerPort }, macB, 20480U, 65535U, 0U, TcpIp::TcpSocketSettings{}, localPort, localSequence);
	simulatedNowMs = 10000U;
	VHAL_CHECK_EQ(host.CloseTcp(socket), ResultStatus::ok);
	VHAL_CHECK(Deliver(link, FromPeer(macB, addressB, addressA, MakeSegment(peerPort, localPort, 20481U, localSequence + 2U, tcpAck, 65535U), 0x0400U)));
	host.Poll();
	VHAL_CHECK(Deliver(link, FromPeer(macB, addressB, addressA, MakeSegment(peerPort, localPort, 20481U, localSequence + 2U, static_cast<uint8>(tcpFin | tcpAck), 65535U), 0x0401U)));
	host.Poll();

	simulatedNowMs = 11999U;
	host.Poll();
	Result<TcpIp::TcpSocket> early = host.ConnectTcp(Endpoint{ addressB, unansweredPort }, TcpIp::TcpSocketSettings{});
	VHAL_CHECK(early.IsErr());
	if (early.IsErr()) {
		VHAL_CHECK_EQ(early.Error(), ResultStatus::busy);
	}

	simulatedNowMs = 12000U;
	host.Poll();
	VHAL_CHECK(host.ConnectTcp(Endpoint{ addressB, unansweredPort }, TcpIp::TcpSocketSettings{}).IsOk());
}


int main() {
	GiveUpTimeIsTheBuilders();
	RetransmissionWaitsForTheBuildersMinimum();
	TimeWaitIsTwiceTheBuildersLifetime();
	OpeningAndTransferBothWays();
	ZeroWindowAndItsOpening();
	KeepAliveWaitsForIdleTimeAndAnsweredProbesDoNotEndIt();
	CloseFromOurSide();
	CloseFromPeerSide();
	TimeWaitLastsTwoMsl();
	ReleasedFinWait2EndsAfterTwoMsl();
	return VhalCheck::Finish("TestInterfaceTcpClock");
}
