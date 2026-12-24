#include "TcpInterfaceTestSupport.h"
#include "TcpMemoryTestAccess.h"
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Protocols/Network/TcpIp/TcpSegment.h>
#include <Protocols/Network/TcpIp/TcpSocket.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <span>
#include <vector>


// The limits of the server side at their largest or smallest values, each run with the clock starting shortly before its wrap, so that the
// timers and the ages cross the wrap of the 32-bit clock. The four runs are:
// - a backlog of 255 on a listener of an interface with one connection, and 16 listeners. The one slot is the limit: a SYN finds no room while it
//   is busy, and the room comes back when the half-open connection times out, 10 s after its SYN, across the wrap.
// - TcpTimeWait(255), filled and overfilled, with the largest segment lifetime (2 MSL is 2^31 - 2 ms, about 24.8 days). The entries are made by
//   256 connections of a server that closes each one at once; the 256th replaces the oldest entry, and the entries expire at 2 MSL from their
//   start, across the wrap.
// - TcpOutOfOrder(16) with 17 gaps: 17 segments beyond the gaps, the 17th finds the list full and is dropped, and the peer's fills of the gaps
//   and its resend of the dropped segment deliver 34 bytes in order.
// - Rings of 536 and of 65535 bytes from an allocator that counts its blocks, with 200 KB each way between a client and a server of two
//   interfaces, then both sides closed. Every block is back after the close.
using namespace InterfaceTest;


inline constexpr uint32 wrapStartMs = 0xFFFFFF00U;
inline constexpr uint32 maximumSegmentLifetimeMs = 1073741823U;
inline constexpr uint32 twoMaximumSegmentLifetimesMs = 2U * maximumSegmentLifetimeMs;
inline constexpr uint16 limitListenerPort = 3000U;
inline constexpr uint16 timeWaitListenerPort = 4000U;
inline constexpr uint16 firstPeerPort = 40000U;
inline constexpr std::size_t timeWaitEntries = 255U;
inline constexpr std::size_t transferTotalBytes = 204800U;
inline constexpr uint16 transferServerPort = 5100U;
inline constexpr uint32 peerSequenceStart = 9000U;


// A host of 16 listeners and one connection: the limit of the slots is the one that a backlog of 255 meets.
inline constexpr auto BuildLimitsOneSlot() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(1U).TcpListeners(16U).Statistics();
}


// Two connections, the TIME-WAIT table of 255 entries and the largest segment lifetime.
inline constexpr auto BuildTimeWaitFull() {
	return TcpIp::InterfaceBuilder()
		.Clock<&SimulatedNowMs>()
		.Random<&TcpTestRandom>()
		.Tcp(2U)
		.TcpListeners(1U)
		.TcpTimeWait(timeWaitEntries)
		.TcpMaximumSegmentLifetimeMs(maximumSegmentLifetimeMs);
}


// One connection with the out-of-order ranges of the builder's maximum.
inline constexpr auto BuildOutOfOrderSixteen() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(1U).TcpOutOfOrder(16U);
}


// The two ends of the transfer: two connections, a listener, and the rings of the allocator.
inline constexpr auto BuildTransferEnd() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(2U).TcpListeners(1U).TcpBuffersFromAllocator();
}


using LimitsOneSlotInterface = TcpIp::Interface<&BuildLimitsOneSlot>;
using TimeWaitFullInterface = TcpIp::Interface<&BuildTimeWaitFull>;
using OutOfOrderSixteenInterface = TcpIp::Interface<&BuildOutOfOrderSixteen>;
using TransferEndInterface = TcpIp::Interface<&BuildTransferEnd>;


// The ISS of the SYN,ACK that the host sent for the acknowledgment number, or 0 when there is none in the log.
static uint32 SynAckSequenceOf(const SimulatedLink& link, uint32 acknowledgment) {
	std::size_t total = link.SentCount();
	std::size_t first = total > SimulatedLink::logDepth ? total - SimulatedLink::logDepth : 0U;
	for (std::size_t index = total; index > first; index--) {
		std::size_t frame = index - 1U;
		if (SentIsTcp(link, frame) && SentFlags(link, frame) == static_cast<uint8>(tcpSyn | tcpAck) && SentAcknowledgment(link, frame) == acknowledgment) {
			return SentSequence(link, frame);
		}
	}

	return 0U;
}


// A segment of a peer with a payload, to the host's port, from the peer's address and MAC.
static TestFrame PeerPayloadFrame(Endpoint peer, uint16 hostPort, uint32 sequence, uint32 acknowledgment, uint8 flags, std::span<const uint8> payload) {
	TcpIp::TcpSegment segment = MakeSegment(peer.port, hostPort, sequence, acknowledgment, flags, 4000U);
	segment.data = payload;
	return PeerSegment(macB, macA, peer.address, addressA, segment, 0x0500U);
}


// Opens a connection from the peer to the listener, takes it, and closes it at once. The host's FIN is acknowledged by the peer, so the
// connection is released in FIN-WAIT-2, and it becomes an entry of the TIME-WAIT table. The peer's ISN is the same for each, since its
// four-tuple is new. Returns false when the handshake did not go as the script says.
static bool CloseFromListener(TimeWaitFullInterface& host, SimulatedLink& link, TcpIp::TcpListener listener, Endpoint peer) {
	uint32 peerSequence = peerSequenceStart;
	TcpIp::TcpSegment syn = MakeSegment(peer.port, timeWaitListenerPort, peerSequence, 0U, tcpSyn, 4000U);
	syn.maximumSegmentSize = 1460U;
	if (!Deliver(link, PeerSegment(macB, macA, peer.address, addressA, syn, 0x0600U))) {
		return false;
	}

	host.Poll();
	uint32 hostSequence = SynAckSequenceOf(link, peerSequence + 1U);
	if (hostSequence == 0U) {
		return false;
	}

	TcpIp::TcpSegment ack = MakeSegment(peer.port, timeWaitListenerPort, peerSequence + 1U, hostSequence + 1U, tcpAck, 4000U);
	if (!Deliver(link, PeerSegment(macB, macA, peer.address, addressA, ack, 0x0601U))) {
		return false;
	}

	host.Poll();
	Result<TcpIp::TcpSocket> accepted = host.AcceptTcp(listener);
	if (accepted.IsErr()) {
		return false;
	}

	std::size_t before = link.SentCount();
	if (host.CloseTcp(accepted.Value()) != ResultStatus::ok) {
		return false;
	}

	host.Poll();
	uint32 finSequence = 0U;
	for (std::size_t index = before; index < link.SentCount(); index++) {
		if (SentIsTcp(link, index) && (SentFlags(link, index) & tcpFin) != 0U) {
			finSequence = SentSequence(link, index);
		}
	}

	if (finSequence == 0U) {
		return false;
	}

	TcpIp::TcpSegment finAck = MakeSegment(peer.port, timeWaitListenerPort, peerSequence + 1U, finSequence + 1U, tcpAck, 4000U);
	if (!Deliver(link, PeerSegment(macB, macA, peer.address, addressA, finAck, 0x0602U))) {
		return false;
	}

	host.Poll();
	return TcpIp::TcpMemoryTestAccess::BusyCount(host) == 0U;
}


// The answer of an entry of TIME-WAIT, or of nothing, to an old byte of the peer: an ACK while the entry lives, and a RST once it is gone. Returns
// true for an ACK.
static bool EntryAnswersAck(TimeWaitFullInterface& host, SimulatedLink& link, Endpoint peer) {
	std::array<uint8, 1U> payload{ 0x61U };
	std::size_t before = link.SentCount();
	VHAL_CHECK(Deliver(link, PeerPayloadFrame(peer, timeWaitListenerPort, peerSequenceStart, 0U, tcpAck, payload)));
	host.Poll();
	VHAL_CHECK(link.SentCount() > before);
	std::size_t answer = LastSentTcpIndex(link);
	if ((SentFlags(link, answer) & tcpRst) != 0U) {
		return false;
	}

	return SentFlags(link, answer) == tcpAck;
}


// The listeners and the backlog, with one slot. Sixteen listeners take sixteen ports, and the next ListenTcp finds none. A backlog of 255 is
// accepted, and 0 is not. One slot is the limit of the backlog: a second SYN finds no room while the first holds the slot, and the slot is
// given back when the half-open connection times out, 10 s after its SYN, across the wrap of the clock.
static void SixteenListenersAndBacklogOfTwoFiftyFive() {
	simulatedNowMs = wrapStartMs;
	SimulatedLink link(macA);
	LimitsOneSlotInterface host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);

	TcpIp::TcpListenerSettings widest;
	widest.backlog = 255U;
	std::array<TcpIp::TcpListener, 16U> listeners{};
	for (std::size_t index = 0U; index < 16U; index++) {
		Result<TcpIp::TcpListener> opened = host.ListenTcp(static_cast<uint16>(limitListenerPort + index), widest);
		VHAL_CHECK(opened.IsOk());
		listeners[index] = opened.Value();
	}

	VHAL_CHECK_EQ(host.ListenTcp(static_cast<uint16>(limitListenerPort + 16U), widest).Error(), ResultStatus::busy);
	VHAL_CHECK_EQ(host.ListenTcp(0U, widest).Error(), ResultStatus::busy);
	TcpIp::TcpListenerSettings noBacklog;
	noBacklog.backlog = 0U;
	VHAL_CHECK_EQ(host.ListenTcp(static_cast<uint16>(limitListenerPort + 20U), noBacklog).Error(), ResultStatus::invalidParameter);

	VHAL_CHECK_EQ(host.CloseTcpListener(listeners[0U]), ResultStatus::ok);
	Result<TcpIp::TcpListener> reopened = host.ListenTcp(0U, widest);
	VHAL_CHECK(reopened.IsOk());
	VHAL_CHECK(host.LocalPortOf(reopened.Value()).Value() >= 49152U);

	LearnPeer(host, link, Endpoint{ addressB, firstPeerPort }, macB);
	Endpoint firstPeer{ addressB, firstPeerPort };
	Endpoint secondPeer{ addressB, static_cast<uint16>(firstPeerPort + 1U) };
	TcpIp::TcpSegment syn = MakeSegment(firstPeer.port, static_cast<uint16>(limitListenerPort + 1U), 1000U, 0U, tcpSyn, 4000U);
	syn.maximumSegmentSize = 1460U;
	VHAL_CHECK(Deliver(link, PeerSegment(macB, macA, addressB, addressA, syn, 0x0700U)));
	host.Poll();
	VHAL_CHECK(SynAckSequenceOf(link, 1001U) != 0U);

	TcpIp::TcpSegment second = MakeSegment(secondPeer.port, static_cast<uint16>(limitListenerPort + 2U), 2000U, 0U, tcpSyn, 4000U);
	second.maximumSegmentSize = 1460U;
	std::size_t dropped = host.GetTcpStatistics().connectionsDropped;
	VHAL_CHECK(Deliver(link, PeerSegment(macB, macA, addressB, addressA, second, 0x0701U)));
	host.Poll();
	VHAL_CHECK(SynAckSequenceOf(link, 2001U) == 0U);
	VHAL_CHECK_EQ(host.GetTcpStatistics().connectionsDropped, dropped + 1U);

	// Ten seconds after the first SYN, the handshake time-out ends it; the wrap of the clock lies in between.
	simulatedNowMs = wrapStartMs + 9800U;
	host.Poll();
	VHAL_CHECK_EQ(SynAckSequenceOf(link, 2001U), 0U);
	simulatedNowMs = wrapStartMs + 10000U;
	host.Poll();
	VHAL_CHECK_EQ(TcpIp::TcpMemoryTestAccess::BusyCount(host), static_cast<std::size_t>(0U));
	VHAL_CHECK(Deliver(link, PeerSegment(macB, macA, addressB, addressA, second, 0x0702U)));
	host.Poll();
	VHAL_CHECK(SynAckSequenceOf(link, 2001U) != 0U);
}


// TcpTimeWait(255), filled and overfilled, with the largest segment lifetime and the clock before its wrap. The 256 connections are opened from
// the peer one after another, and each is closed by the host at once, so that its entry is taken over. Entry i starts at wrapStartMs + 1000 i, so
// the 256th replaces entry 0, the oldest. The checks: 255 entries answer the old byte of their peer, the replaced one does not, and each entry
// lives 2 MSL from its start: it answers just before that time and does not answer just after it, across the wrap.
static void TimeWaitFilledAndOverfilledWithLargestLifetime() {
	simulatedNowMs = wrapStartMs;
	SimulatedLink link(macA);
	TimeWaitFullInterface host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	Result<TcpIp::TcpListener> listener = host.ListenTcp(timeWaitListenerPort);
	VHAL_CHECK(listener.IsOk());
	LearnPeer(host, link, Endpoint{ addressB, firstPeerPort }, macB);

	std::array<uint32, timeWaitEntries + 1U> startMs{};
	for (std::size_t index = 0U; index <= timeWaitEntries; index++) {
		simulatedNowMs = wrapStartMs + static_cast<uint32>(index) * 1000U;
		startMs[index] = simulatedNowMs;
		Endpoint peer{ addressB, static_cast<uint16>(firstPeerPort + index) };
		VHAL_CHECK(CloseFromListener(host, link, listener.Value(), peer));
	}

	// The entries 1 to 255 are the table now: each answers its peer's old byte, and entry 0 has been replaced.
	simulatedNowMs = wrapStartMs + static_cast<uint32>(timeWaitEntries + 1U) * 1000U + 500U;
	host.Poll();
	VHAL_CHECK(!EntryAnswersAck(host, link, Endpoint{ addressB, firstPeerPort }));
	for (std::size_t index = 1U; index <= timeWaitEntries; index++) {
		Endpoint peer{ addressB, static_cast<uint16>(firstPeerPort + index) };
		VHAL_CHECK(EntryAnswersAck(host, link, peer));
	}

	// Entry 1 lives 2 MSL from its start: answered just before, and not just after. Entry 255 is alive then, since it started 254 s later.
	uint32 firstExpiry = startMs[1U] + twoMaximumSegmentLifetimesMs;
	simulatedNowMs = firstExpiry - 200U;
	host.Poll();
	VHAL_CHECK(EntryAnswersAck(host, link, Endpoint{ addressB, static_cast<uint16>(firstPeerPort + 1U) }));
	simulatedNowMs = firstExpiry + 200U;
	host.Poll();
	VHAL_CHECK(!EntryAnswersAck(host, link, Endpoint{ addressB, static_cast<uint16>(firstPeerPort + 1U) }));

	uint32 lastExpiry = startMs[timeWaitEntries] + twoMaximumSegmentLifetimesMs;
	simulatedNowMs = lastExpiry - 200U;
	host.Poll();
	VHAL_CHECK(EntryAnswersAck(host, link, Endpoint{ addressB, static_cast<uint16>(firstPeerPort + timeWaitEntries) }));
	simulatedNowMs = lastExpiry + 200U;
	host.Poll();
	VHAL_CHECK(!EntryAnswersAck(host, link, Endpoint{ addressB, static_cast<uint16>(firstPeerPort + timeWaitEntries) }));
	VHAL_CHECK_EQ(TcpIp::TcpMemoryTestAccess::BusyCount(host), static_cast<std::size_t>(0U));
}


// Delivers one byte of the peer at the given offset of its stream, and polls the host. The byte is the offset itself.
static void DeliverByte(OutOfOrderSixteenInterface& host, SimulatedLink& link, Endpoint remote, uint16 localPort, uint32 localSequence, uint32 offset) {
	std::array<uint8, 1U> payload{ static_cast<uint8>(offset) };
	VHAL_CHECK(Deliver(link, PeerPayloadFrame(remote, localPort, peerSequenceStart + 1U + offset, localSequence + 1U, tcpAck, payload)));
	host.Poll();
}


// The out-of-order ranges with 17 gaps and the clock before its wrap. The peer sends the odd bytes 1, 3, ..., 33 first: 16 of them make the
// full list, and the 17th, byte 33, touches no range and is dropped. The even bytes then fill the gaps in order; the host publishes up to byte
// 33, and byte 33 must be sent again. The application reads the 34 bytes in order once the last one arrives.
static void SeventeenGapsWithSixteenRanges() {
	simulatedNowMs = wrapStartMs;
	SimulatedLink link(macA);
	OutOfOrderSixteenInterface host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	Endpoint remote{ addressB, 80U };
	TcpIp::TcpSocketSettings settings;
	uint16 localPort = 0U;
	uint32 localSequence = 0U;
	TcpIp::TcpSocket socket = OpenScripted(host, link, remote, macB, peerSequenceStart, 4000U, 0U, settings, localPort, localSequence);
	VHAL_CHECK(socket.IsValid());

	for (uint32 offset = 1U; offset <= 31U; offset += 2U) {
		DeliverByte(host, link, remote, localPort, localSequence, offset);
		VHAL_CHECK_EQ(SentAcknowledgment(link, LastSentTcpIndex(link)), peerSequenceStart + 1U);
	}

	std::size_t before = link.SentCount();
	DeliverByte(host, link, remote, localPort, localSequence, 33U);
	VHAL_CHECK(link.SentCount() > before);
	VHAL_CHECK_EQ(SentAcknowledgment(link, LastSentTcpIndex(link)), peerSequenceStart + 1U);
	std::array<uint8, 64U> early{};
	VHAL_CHECK_EQ(host.ReceiveTcp(socket, early).Error(), ResultStatus::timeout);

	for (uint32 offset = 0U; offset <= 32U; offset += 2U) {
		DeliverByte(host, link, remote, localPort, localSequence, offset);
	}

	// Byte 32 is in order and alone, so its ACK waits for the delayed-ACK time of 200 ms (RFC 9293 section 3.8.6.3).
	simulatedNowMs += 200U;
	host.Poll();
	VHAL_CHECK_EQ(SentAcknowledgment(link, LastSentTcpIndex(link)), peerSequenceStart + 1U + 33U);
	DeliverByte(host, link, remote, localPort, localSequence, 33U);
	simulatedNowMs += 200U;
	host.Poll();
	VHAL_CHECK_EQ(SentAcknowledgment(link, LastSentTcpIndex(link)), peerSequenceStart + 1U + 34U);

	std::array<uint8, 64U> received{};
	Result<uint32> got = host.ReceiveTcp(socket, received);
	VHAL_CHECK(got.IsOk());
	VHAL_CHECK_EQ(got.Value(), 34U);
	for (uint32 offset = 0U; offset < 34U; offset++) {
		VHAL_CHECK_EQ(received[offset], static_cast<uint8>(offset));
	}

	VHAL_CHECK_EQ(host.AbortTcp(socket), ResultStatus::ok);
}


// Two interfaces on one wire, a client and a server with a listener. The client sends 200 KB to the server and the server sends 200 KB back,
// with rings of ringBytes on both ends. Each step sends what the rings take, polls both ends and reads what came, and the
// step advances the clock by a millisecond, so the transfer crosses the wrap of the clock. Both sides then close, and every block comes back.
static void TransferBothWays(uint32 ringBytes) {
	simulatedNowMs = wrapStartMs - 4096U;
	SimulatedLink linkClient(macA);
	SimulatedLink linkServer(macB);
	SimulatedLink::Connect(linkClient, linkServer);
	CountingPinnedAllocator clientAllocator;
	CountingPinnedAllocator serverAllocator;
	TransferEndInterface client(linkClient);
	TransferEndInterface server(linkServer);
	VHAL_CHECK_EQ(client.SetTcpAllocator(clientAllocator), ResultStatus::ok);
	VHAL_CHECK_EQ(server.SetTcpAllocator(serverAllocator), ResultStatus::ok);
	VHAL_CHECK_EQ(client.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	VHAL_CHECK_EQ(server.SetAddress(addressB, netmask24, noAddress), ResultStatus::ok);

	TcpIp::TcpListenerSettings listenerSettings;
	listenerSettings.sendBytes = ringBytes;
	listenerSettings.receiveBytes = ringBytes;
	Result<TcpIp::TcpListener> listening = server.ListenTcp(transferServerPort, listenerSettings);
	VHAL_CHECK(listening.IsOk());
	TcpIp::TcpSocketSettings socketSettings;
	socketSettings.sendBytes = ringBytes;
	socketSettings.receiveBytes = ringBytes;
	Result<TcpIp::TcpSocket> opened = client.ConnectTcp(Endpoint{ addressB, transferServerPort }, socketSettings);
	VHAL_CHECK(opened.IsOk());
	TcpIp::TcpSocket clientSocket = opened.Value();

	std::vector<uint8> fromClient(transferTotalBytes);
	std::vector<uint8> fromServer(transferTotalBytes);
	for (std::size_t index = 0U; index < transferTotalBytes; index++) {
		fromClient[index] = static_cast<uint8>(index * 7U + 3U);
		fromServer[index] = static_cast<uint8>(index * 13U + 101U);
	}

	std::vector<uint8> atServer;
	std::vector<uint8> atClient;
	atServer.reserve(transferTotalBytes);
	atClient.reserve(transferTotalBytes);
	TcpIp::TcpSocket serverSocket;
	bool serverAccepted = false;
	std::size_t sentClient = 0U;
	std::size_t sentServer = 0U;
	std::array<uint8, 1024U> chunk{};
	for (std::size_t round = 0U; round < 2000000U && (atServer.size() < transferTotalBytes || atClient.size() < transferTotalBytes); round++) {
		simulatedNowMs += 1U;
		if (!serverAccepted) {
			Result<TcpIp::TcpSocket> accepted = server.AcceptTcp(listening.Value());
			if (accepted.IsOk()) {
				serverSocket = accepted.Value();
				serverAccepted = true;
			}
		}

		if (sentClient < transferTotalBytes) {
			Result<uint32> taken = client.SendTcp(clientSocket, std::span<const uint8>(fromClient.data() + sentClient, transferTotalBytes - sentClient));
			if (taken.IsOk()) {
				sentClient += taken.Value();
			}
		}

		if (serverAccepted && sentServer < transferTotalBytes) {
			Result<uint32> taken = server.SendTcp(serverSocket, std::span<const uint8>(fromServer.data() + sentServer, transferTotalBytes - sentServer));
			if (taken.IsOk()) {
				sentServer += taken.Value();
			}
		}

		client.Poll();
		server.Poll();
		client.Poll();
		server.Poll();
		if (serverAccepted) {
			Result<uint32> got = server.ReceiveTcp(serverSocket, chunk);
			if (got.IsOk()) {
				atServer.insert(atServer.end(), chunk.begin(), chunk.begin() + got.Value());
			}
		}

		Result<uint32> back = client.ReceiveTcp(clientSocket, chunk);
		if (back.IsOk()) {
			atClient.insert(atClient.end(), chunk.begin(), chunk.begin() + back.Value());
		}
	}

	VHAL_CHECK(serverAccepted);
	VHAL_CHECK_EQ(atServer.size(), transferTotalBytes);
	VHAL_CHECK_EQ(atClient.size(), transferTotalBytes);
	VHAL_CHECK(atServer == fromClient);
	VHAL_CHECK(atClient == fromServer);

	VHAL_CHECK_EQ(client.CloseTcp(clientSocket), ResultStatus::ok);
	for (std::size_t round = 0U; round < 500U; round++) {
		simulatedNowMs += 1U;
		client.Poll();
		server.Poll();
	}

	Result<uint32> end = server.ReceiveTcp(serverSocket, chunk);
	VHAL_CHECK(end.IsErr());
	VHAL_CHECK_EQ(end.Error(), ResultStatus::connectionClosed);
	VHAL_CHECK_EQ(server.CloseTcp(serverSocket), ResultStatus::ok);
	for (std::size_t round = 0U; round < 500U; round++) {
		simulatedNowMs += 1U;
		client.Poll();
		server.Poll();
	}

	VHAL_CHECK_EQ(TcpIp::TcpMemoryTestAccess::BusyCount(client), static_cast<std::size_t>(0U));
	VHAL_CHECK_EQ(TcpIp::TcpMemoryTestAccess::BusyCount(server), static_cast<std::size_t>(0U));
	VHAL_CHECK_EQ(clientAllocator.live.size(), static_cast<std::size_t>(0U));
	VHAL_CHECK_EQ(serverAllocator.live.size(), static_cast<std::size_t>(0U));
	VHAL_CHECK_EQ(clientAllocator.invalidReleases, static_cast<std::size_t>(0U));
	VHAL_CHECK_EQ(serverAllocator.invalidReleases, static_cast<std::size_t>(0U));
}


int main() {
	SixteenListenersAndBacklogOfTwoFiftyFive();
	TimeWaitFilledAndOverfilledWithLargestLifetime();
	SeventeenGapsWithSixteenRanges();
	TransferBothWays(536U);
	TransferBothWays(65535U);
	return VhalCheck::Finish("TestTcpServerLimits");
}
