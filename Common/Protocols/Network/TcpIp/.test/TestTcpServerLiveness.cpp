#include "TcpInterfaceTestSupport.h"
#include "TcpMemoryTestAccess.h"
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Protocols/Network/TcpIp/TcpSegment.h>
#include <Protocols/Network/TcpIp/TcpSocket.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <array>
#include <cstddef>
#include <span>


// The liveness of a server with Tcp(3) and two listeners, one with keep-alive and one without, against the peers that a network can give it:
// one peer that vanishes at each point of a connection, one that never acknowledges our data, one that holds its window at zero and answers
// the probes, one that sends a byte per second, and one that opens and resets in one batch. The application accepts at once, accepts late,
// never accepts, or closes the listener at 20 s. Each pair of peer and application runs once with a listener that has keep-alive (20 s) and
// once with one that has none, with the table's rings and with the rings from an allocator that counts its blocks.
//
// The time after which everything is free comes from the settings and the script, in Derive. The times are these: the handshake time-out
// S = 10 s, the give-up time G = 100 s (RFC 1122 section 4.2.3.5, our default), the keep-alive K = 20 s on one listener, and 2 MSL = 60 s
// (MSL 30 s). The handshake ACK arrives at 1.1 s, the peer's event at 2 s, the byte stream ends at 149 s, and the late accept is at 30 s.
// A connection that nobody accepts and whose peer is silent ends at its last arrival + K + G with keep-alive, since the keep-alive is
// unanswered from then on; without keep-alive nothing ends it, and then only CloseTcpListener (the connection is unaccepted) or AbortTcp
// (accepted) frees it. Those cases are checked as held at the end of the run and freed by the call.
//
// A pair is checked at the times it gives: the slot is busy just before its time and free just after it (200 ms either side), the backlog
// has no room before and has room after the place is freed, and an entry of TIME-WAIT answers a segment before its time and not after. The
// allocator's blocks follow the slots at every poll: two blocks for each busy slot, none for a free one.
using namespace InterfaceTest;


inline constexpr uint16 listenerPortWithKeepAlive = 80U;
inline constexpr uint16 listenerPortWithoutKeepAlive = 81U;
inline constexpr uint32 keepAliveSettingMs = 20000U;
inline constexpr uint16 clientPort = 40000U;
inline constexpr uint16 batchFirstPort = 41000U;
inline constexpr uint16 probeFirstPort = 50000U;
inline constexpr uint32 peerInitialSequence = 5000U;
inline constexpr uint32 firstSynMs = 1000U;
inline constexpr uint32 handshakeMs = 1100U;
inline constexpr uint32 eventMs = 2000U;
inline constexpr uint32 lastByteMs = 149000U;
inline constexpr uint32 lateAcceptMs = 30000U;
inline constexpr uint32 listenerCloseMs = 20000U;
inline constexpr uint32 horizonMs = 400000U;
inline constexpr uint32 stepMs = 100U;
inline constexpr uint32 settleMs = 200U;
inline constexpr uint32 ackAfterFinMs = 100U;
inline constexpr uint32 handshakeTimeoutMs = 10000U;
inline constexpr uint32 giveUpMs = 100000U;
inline constexpr uint32 twoMslMs = 60000U;
inline constexpr uint32 neverMs = 0U;
// The first time at which a pair is checked: the connection of the peer has been opened by then (it starts at 1 s).
inline constexpr uint32 firstCheckMs = 1200U;
inline constexpr std::size_t maximumLogGap = 16U;
inline constexpr uint16 peerWindow = 4000U;
inline constexpr std::size_t pinnedBlocksPerBusySlot = 2U;


// The peer kinds of the matrix. Each one is a script of frames that a peer sends, and the point where it stops.
enum class LivenessPeer : uint8 {
	synOnly,
	vanishAfterHandshake,
	vanishMidData,
	ourFinSilent,
	ourFinAcked,
	neverAckData,
	zeroWindow,
	peerFinSilent,
	openReset,
	oneBytePerSecond
};


// The applications of the matrix: when they accept, and whether they close the listener.
enum class LivenessApp : uint8 {
	acceptAtOnce,
	acceptLate,
	neverAccept,
	closeListener
};


inline constexpr std::size_t peerKindCount = 10U;
inline constexpr std::size_t appKindCount = 4U;


inline constexpr auto BuildLivenessTable() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(3U).TcpListeners(2U).Statistics();
}


inline constexpr auto BuildLivenessAllocator() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(3U).TcpListeners(2U).TcpBuffersFromAllocator().Statistics();
}


using LivenessTableInterface = TcpIp::Interface<&BuildLivenessTable>;
using LivenessAllocatorInterface = TcpIp::Interface<&BuildLivenessAllocator>;


// What the settings and the script give for one pair. A time of neverMs means that no timer ends it, so it is held until the call that frees it.
// placeChecked is false when the application closes the listener, since then there is no listener to ask for room. entryFreeMs is the end of the
// TIME-WAIT entry that the pair leaves, or neverMs when it leaves none.
struct Expectation {
	uint32 slotFreeMs = neverMs;
	uint32 placeFreeMs = neverMs;
	bool placeChecked = true;
	uint32 entryFreeMs = neverMs;
};


// The state of the one peer of a run, and of the application that serves it.
struct PeerRun {
	LivenessPeer kind = LivenessPeer::synOnly;
	LivenessApp app = LivenessApp::acceptAtOnce;
	Endpoint peer{ addressB, clientPort };
	uint16 listenerPort = listenerPortWithKeepAlive;
	TcpIp::TcpListener listener;
	bool listenerOpen = false;
	bool accepted = false;
	TcpIp::TcpSocket handle;
	bool hostSynAckSeen = false;
	uint32 hostSequence = 0U;
	bool hostFinSeen = false;
	uint32 hostFinSequence = 0U;
	uint32 finAckAtMs = 0U;
	bool finAckDue = false;
	uint32 peerNext = peerInitialSequence + 1U;
	std::size_t replyCount = 0U;
	std::size_t scanned = 0U;
	uint16 nextProbePort = probeFirstPort;
	uint32 nextProbeSequence = 7000U;
	bool handshakeSent = false;
};


// The expectation of each pair. The times are the ones in the comment at the top of the file, and each row is the end of the connection's last
// timer or of its last call, whichever comes first.
static Expectation Derive(LivenessPeer kind, LivenessApp app, uint32 keepAliveMs) {
	Expectation expected;
	bool keepAlive = keepAliveMs > 0U;
	if (app == LivenessApp::closeListener) {
		expected.placeChecked = false;
		expected.slotFreeMs = listenerCloseMs;
		if (kind == LivenessPeer::synOnly) {
			expected.slotFreeMs = firstSynMs + handshakeTimeoutMs;
		} else if (kind == LivenessPeer::openReset) {
			expected.slotFreeMs = firstSynMs;
		}

		return expected;
	}

	if (kind == LivenessPeer::synOnly) {
		expected.slotFreeMs = firstSynMs + handshakeTimeoutMs;
		expected.placeFreeMs = expected.slotFreeMs;
		return expected;
	}

	if (kind == LivenessPeer::openReset) {
		expected.slotFreeMs = firstSynMs;
		expected.placeFreeMs = firstSynMs;
		return expected;
	}

	if (app == LivenessApp::neverAccept) {
		// Unaccepted: the peer's last arrival starts the keep-alive, and the give-up ends the connection and its place together.
		uint32 lastArrival = handshakeMs;
		if (kind == LivenessPeer::vanishMidData || kind == LivenessPeer::peerFinSilent) {
			lastArrival = eventMs;
		} else if (kind == LivenessPeer::oneBytePerSecond) {
			lastArrival = lastByteMs;
		} else if (kind == LivenessPeer::zeroWindow) {
			// The peer answers the keep-alives, so it lives on: held by design.
			return expected;
		}

		if (keepAlive) {
			expected.slotFreeMs = lastArrival + keepAliveSettingMs + giveUpMs;
			expected.placeFreeMs = expected.slotFreeMs;
		}

		return expected;
	}

	// Accepted at once (1.1 s) or late (30 s). The place is free at the accept. The slot follows the peer's script, with A the accept time:
	// vanishAfterHandshake: the keep-alive from 1.1 s ends at 1.1 + K + G, and without keep-alive nothing ends it.
	// vanishMidData: the same from the data at 2 s. ourFinSilent: the FIN goes out at A, and its give-up runs from the send, A + G; with a
	// keep-alive that was outstanding before A (A > 1.1 s), it still runs in FIN-WAIT-1 and ends first, at 1.1 + K + G.
	// ourFinAcked: the FIN is acknowledged 0.1 s after A, the connection is released in FIN-WAIT-2 and its TIME-WAIT entry lives 2 MSL from there.
	// neverAckData: our data goes out at A and its give-up runs from the first send, A + G, or the keep-alive's 1.1 + K + G when it came first.
	// zeroWindow: the peer answers every probe and every keep-alive, so the progress is renewed: held by design.
	// peerFinSilent: the peer's FIN at 2 s is read at once and our FIN goes out then (A = 1.1 s), so the give-up is 2 + G; for a late accept
	// the keep-alive from 2 s ends first when there is one, at 2 + K + G, and closeWait and lastAck both keep it running (SendingAllowed).
	// oneBytePerSecond: the last byte at 149 s starts the keep-alive, so the end is 149 + K + G.
	uint32 acceptMs = app == LivenessApp::acceptAtOnce ? handshakeMs : lateAcceptMs;
	expected.placeFreeMs = acceptMs;
	switch (kind) {
		case LivenessPeer::vanishAfterHandshake:
			if (keepAlive) {
				expected.slotFreeMs = handshakeMs + keepAliveSettingMs + giveUpMs;
			}
			break;
		case LivenessPeer::vanishMidData:
			if (keepAlive) {
				expected.slotFreeMs = eventMs + keepAliveSettingMs + giveUpMs;
			}
			break;
		case LivenessPeer::ourFinSilent:
			// The FIN goes out at the accept, and its give-up runs from the send. A keep-alive that is outstanding since before the accept
			// still runs in FIN-WAIT-1 and ends first.
			expected.slotFreeMs = acceptMs + giveUpMs;
			if (keepAlive && acceptMs > handshakeMs) {
				expected.slotFreeMs = handshakeMs + keepAliveSettingMs + giveUpMs;
			}
			break;
		case LivenessPeer::ourFinAcked:
			expected.slotFreeMs = acceptMs + ackAfterFinMs;
			expected.entryFreeMs = expected.slotFreeMs + twoMslMs;
			break;
		case LivenessPeer::neverAckData:
			expected.slotFreeMs = acceptMs + giveUpMs;
			if (keepAlive && acceptMs > handshakeMs) {
				expected.slotFreeMs = handshakeMs + keepAliveSettingMs + giveUpMs;
			}
			break;
		case LivenessPeer::zeroWindow:
			// The probes are answered, so the progress is renewed: held by design until AbortTcp.
			break;
		case LivenessPeer::peerFinSilent:
			if (app == LivenessApp::acceptAtOnce) {
				expected.slotFreeMs = eventMs + giveUpMs;
			} else if (keepAlive) {
				expected.slotFreeMs = eventMs + keepAliveSettingMs + giveUpMs;
			} else {
				expected.slotFreeMs = acceptMs + giveUpMs;
			}
			break;
		case LivenessPeer::oneBytePerSecond:
			if (keepAlive) {
				expected.slotFreeMs = lastByteMs + keepAliveSettingMs + giveUpMs;
			}
			break;
		case LivenessPeer::synOnly:
		case LivenessPeer::openReset:
			break;
	}

	return expected;
}


// A SYN of the peer to the host's port, with its initial sequence number and the window and MSS of a peer.
static TestFrame PeerSyn(Endpoint peer, uint16 hostPort, uint32 sequence) {
	TcpIp::TcpSegment syn = MakeSegment(peer.port, hostPort, sequence, 0U, tcpSyn, peerWindow);
	syn.maximumSegmentSize = 1460U;
	return PeerSegment(macB, macA, peer.address, addressA, syn, 0x0400U);
}


// A segment of the peer with a payload, to the host's port.
static TestFrame PeerPayload(Endpoint peer, uint16 hostPort, uint32 sequence, uint32 acknowledgment, uint8 flags, uint16 window, std::span<const uint8> payload) {
	TcpIp::TcpSegment segment = MakeSegment(peer.port, hostPort, sequence, acknowledgment, flags, window);
	segment.data = payload;
	return PeerSegment(macB, macA, peer.address, addressA, segment, 0x0400U);
}


// The number of busy slots of the stack: those that are not free, in either build.
template <typename HostType>
static std::size_t BusySlots(const HostType& host) {
	return TcpIp::TcpMemoryTestAccess::BusyCount(host);
}


// True when the log holds a SYN,ACK with the given acknowledgment number, sent to any port.
static bool SawSynAck(const SimulatedLink& link, uint32 acknowledgment) {
	std::size_t total = link.SentCount();
	std::size_t first = total > SimulatedLink::logDepth ? total - SimulatedLink::logDepth : 0U;
	for (std::size_t index = first; index < total; index++) {
		if (SentIsTcp(link, index) && SentFlags(link, index) == static_cast<uint8>(tcpSyn | tcpAck) && SentAcknowledgment(link, index) == acknowledgment) {
			return true;
		}
	}

	return false;
}


// Checks the number of busy slots of the stack.
template <typename HostType>
static void CheckBusy(const HostType& host, std::size_t expected) {
	std::size_t busy = BusySlots(host);
	VHAL_CHECK_EQ(busy, expected);
}


// The room of a listener: a SYN from a new port that the listener answers with a SYN,ACK. Its RST follows in the same batch, so the connection it
// opens ends at once, and the room is what it was before the probe.
template <typename HostType>
static bool ProbeRoom(HostType& host, SimulatedLink& link, PeerRun& run) {
	Endpoint probe{ addressB, run.nextProbePort };
	run.nextProbePort = static_cast<uint16>(run.nextProbePort + 1U);
	uint32 sequence = run.nextProbeSequence;
	run.nextProbeSequence = run.nextProbeSequence + 2U;
	VHAL_CHECK(Deliver(link, PeerSyn(probe, run.listenerPort, sequence)));
	VHAL_CHECK(Deliver(link, PeerFrame(probe, macB, macA, addressA, run.listenerPort, sequence + 1U, 0U, tcpRst, 0U)));
	host.Poll();
	return SawSynAck(link, sequence + 1U);
}


// The frames that the peer sends at time now, before the host polls. The batch of openReset is at the first SYN.
static void InjectPeerScript(SimulatedLink& link, PeerRun& run, uint32 now) {
	bool opening = run.kind == LivenessPeer::openReset;
	uint16 hostPort = run.listenerPort;
	if (now == firstSynMs) {
		if (opening) {
			for (std::size_t index = 0U; index < 3U; index++) {
				Endpoint batchPeer{ addressB, static_cast<uint16>(batchFirstPort + index) };
				uint32 sequence = 6000U + static_cast<uint32>(index) * 10U;
				VHAL_CHECK(Deliver(link, PeerSyn(batchPeer, hostPort, sequence)));
				VHAL_CHECK(Deliver(link, PeerFrame(batchPeer, macB, macA, addressA, hostPort, sequence + 1U, 0U, tcpRst, 0U)));
			}

			return;
		}

		VHAL_CHECK(Deliver(link, PeerSyn(run.peer, hostPort, peerInitialSequence)));
		return;
	}

	if (opening || run.kind == LivenessPeer::synOnly) {
		return;
	}

	if (now == handshakeMs) {
		VHAL_CHECK(run.hostSynAckSeen);
		uint16 window = run.kind == LivenessPeer::zeroWindow ? 0U : peerWindow;
		VHAL_CHECK(Deliver(link, PeerFrame(run.peer, macB, macA, addressA, hostPort, peerInitialSequence + 1U, run.hostSequence + 1U, tcpAck, window)));
		run.handshakeSent = true;
		return;
	}

	if (now == eventMs && run.kind == LivenessPeer::vanishMidData) {
		std::array<uint8, 100U> payload{};
		payload.fill(0x6DU);
		VHAL_CHECK(Deliver(link, PeerPayload(run.peer, hostPort, run.peerNext, run.hostSequence + 1U, static_cast<uint8>(tcpPsh | tcpAck), peerWindow, payload)));
		run.peerNext = run.peerNext + 100U;
		return;
	}

	if (now == eventMs && run.kind == LivenessPeer::peerFinSilent) {
		VHAL_CHECK(Deliver(link, PeerFrame(run.peer, macB, macA, addressA, hostPort, run.peerNext, run.hostSequence + 1U, static_cast<uint8>(tcpFin | tcpAck), peerWindow)));
		run.peerNext = run.peerNext + 1U;
		return;
	}

	if (run.kind == LivenessPeer::oneBytePerSecond && now >= eventMs && now <= lastByteMs && (now % 1000U) == 0U) {
		std::array<uint8, 1U> payload{ 0x61U };
		VHAL_CHECK(Deliver(link, PeerPayload(run.peer, hostPort, run.peerNext, run.hostSequence + 1U, tcpAck, peerWindow, payload)));
		run.peerNext = run.peerNext + 1U;
		return;
	}

	if (run.finAckDue && now >= run.finAckAtMs) {
		run.finAckDue = false;
		VHAL_CHECK(Deliver(link, PeerFrame(run.peer, macB, macA, addressA, hostPort, run.peerNext, run.hostFinSequence + 1U, tcpAck, peerWindow)));
		return;
	}

	for (std::size_t reply = 0U; reply < run.replyCount; reply++) {
		VHAL_CHECK(Deliver(link, PeerFrame(run.peer, macB, macA, addressA, hostPort, run.peerNext, run.hostSequence + 1U, tcpAck, 0U)));
	}

	run.replyCount = 0U;
}


// Reads the frames that the host sent since the last call, and keeps what the script needs: the SYN,ACK, the FIN, and one answer for each segment
// of a zero-window peer, given at the next poll.
static void ScanHost(SimulatedLink& link, PeerRun& run, uint32 now) {
	std::size_t total = link.SentCount();
	VHAL_CHECK(total - run.scanned <= maximumLogGap);
	for (std::size_t index = run.scanned; index < total; index++) {
		if (!SentIsTcp(link, index) || SentDestinationPort(link, index) != run.peer.port) {
			continue;
		}

		uint8 flags = SentFlags(link, index);
		if ((flags & tcpRst) != 0U) {
			continue;
		}

		if ((flags & tcpSyn) != 0U && (flags & tcpAck) != 0U && !run.hostSynAckSeen) {
			run.hostSynAckSeen = true;
			run.hostSequence = SentSequence(link, index);
			continue;
		}

		if ((flags & tcpFin) != 0U && !run.hostFinSeen) {
			run.hostFinSeen = true;
			run.hostFinSequence = SentSequence(link, index);
			run.finAckDue = run.kind == LivenessPeer::ourFinAcked;
			run.finAckAtMs = now + ackAfterFinMs;
		}

		if (run.kind == LivenessPeer::zeroWindow && run.handshakeSent) {
			run.replyCount++;
		}
	}

	run.scanned = total;
}


// The application: accepts, closes the listener, reads, and closes an accepted connection when it fails or the peer has closed. It writes the
// data that a peer does not acknowledge, and it closes at once after the accept when the peer's script has our FIN.
template <typename HostType>
static void ApplicationStep(HostType& host, PeerRun& run, uint32 now) {
	if (run.app == LivenessApp::closeListener && now >= listenerCloseMs && run.listenerOpen) {
		VHAL_CHECK_EQ(host.CloseTcpListener(run.listener), ResultStatus::ok);
		run.listenerOpen = false;
		return;
	}

	bool acceptsNow = run.app == LivenessApp::acceptAtOnce || (run.app == LivenessApp::acceptLate && now >= lateAcceptMs);
	if (run.listenerOpen && !run.accepted && acceptsNow) {
		Result<TcpIp::TcpSocket> got = host.AcceptTcp(run.listener);
		if (got.IsOk()) {
			run.accepted = true;
			run.handle = got.Value();
			if (run.kind == LivenessPeer::ourFinSilent || run.kind == LivenessPeer::ourFinAcked) {
				VHAL_CHECK_EQ(host.CloseTcp(run.handle), ResultStatus::ok);
				run.accepted = false;
			} else if (run.kind == LivenessPeer::neverAckData || run.kind == LivenessPeer::zeroWindow) {
				std::array<uint8, 1000U> data{};
				data.fill(0x55U);
				VHAL_CHECK(host.SendTcp(run.handle, std::span<const uint8>(data)).IsOk());
			}
		} else {
			VHAL_CHECK_EQ(got.Error(), ResultStatus::timeout);
		}
	}

	if (run.accepted) {
		std::array<uint8, 256U> buffer{};
		Result<uint32> received = host.ReceiveTcp(run.handle, std::span<uint8>(buffer));
		if (received.IsErr() && received.Error() != ResultStatus::timeout) {
			VHAL_CHECK_EQ(host.CloseTcp(run.handle), ResultStatus::ok);
			run.accepted = false;
		}
	}
}


// The checks at the times of the expectation. Each one is made after the poll and the application of its time.
template <typename HostType, bool FromAllocator>
static void CheckAt(HostType& host, SimulatedLink& link, PeerRun& run, const Expectation& expected, uint32 now) {
	if (expected.slotFreeMs != neverMs) {
		if (now == expected.slotFreeMs + settleMs) {
			CheckBusy(host, 0U);
		}

		if (expected.slotFreeMs >= firstCheckMs + settleMs && now == expected.slotFreeMs - settleMs) {
			CheckBusy(host, 1U);
		}
	} else if (now == horizonMs - settleMs) {
		CheckBusy(host, 1U);
	}

	if (expected.placeChecked && run.listenerOpen) {
		if (expected.placeFreeMs != neverMs && now == expected.placeFreeMs + settleMs) {
			VHAL_CHECK(ProbeRoom(host, link, run));
		}

		if (expected.placeFreeMs != neverMs && expected.placeFreeMs >= firstCheckMs + settleMs && now == expected.placeFreeMs - settleMs) {
			VHAL_CHECK(!ProbeRoom(host, link, run));
		}

		if (expected.placeFreeMs == neverMs && now == horizonMs - settleMs) {
			VHAL_CHECK(!ProbeRoom(host, link, run));
		}
	}

	if (expected.entryFreeMs != neverMs && (now == expected.entryFreeMs - settleMs || now == expected.entryFreeMs + settleMs)) {
		// An old byte of the peer, which the entry answers with an ACK while it lives, and which a listener answers with a RST once it is gone.
		std::array<uint8, 1U> payload{ 0x61U };
		std::size_t before = link.SentCount();
		uint32 oldSequence = peerInitialSequence;
		VHAL_CHECK(Deliver(link, PeerPayload(run.peer, run.listenerPort, oldSequence, run.hostSequence + 1U, tcpAck, peerWindow, payload)));
		host.Poll();
		VHAL_CHECK(link.SentCount() > before);
		std::size_t answer = LastSentTcpIndex(link);
		if (now < expected.entryFreeMs) {
			VHAL_CHECK_EQ(SentFlags(link, answer), tcpAck);
		} else {
			VHAL_CHECK((SentFlags(link, answer) & tcpRst) != 0U);
		}
	}
}


// One pair of a peer and an application, with a listener that has keep-alive keepAliveMs (0 for none), from 0 to the horizon.
template <typename HostType, bool FromAllocator>
static void RunPair(LivenessPeer kind, LivenessApp app, uint32 keepAliveMs) {
	simulatedNowMs = 0U;
	CountingPinnedAllocator allocator;
	SimulatedLink link(macA);
	HostType host(link);
	if constexpr (FromAllocator) {
		VHAL_CHECK_EQ(host.SetTcpAllocator(allocator), ResultStatus::ok);
	}

	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	uint16 port = keepAliveMs > 0U ? listenerPortWithKeepAlive : listenerPortWithoutKeepAlive;
	TcpIp::TcpListenerSettings settings;
	settings.backlog = 1U;
	settings.keepAliveMs = keepAliveMs;
	Result<TcpIp::TcpListener> opened = host.ListenTcp(port, settings);
	VHAL_CHECK(opened.IsOk());
	LearnPeer(host, link, Endpoint{ addressB, clientPort }, macB);

	PeerRun run;
	run.kind = kind;
	run.app = app;
	run.listenerPort = port;
	run.listener = opened.Value();
	run.listenerOpen = true;
	Expectation expected = Derive(kind, app, keepAliveMs);
	for (uint32 now = firstSynMs; now <= horizonMs; now += stepMs) {
		simulatedNowMs = now;
		InjectPeerScript(link, run, now);
		host.Poll();
		ApplicationStep(host, run, now);
		ScanHost(link, run, now);
		CheckAt<HostType, FromAllocator>(host, link, run, expected, now);
		if constexpr (FromAllocator) {
			std::size_t busy = 0U;
			std::size_t holding = 0U;
			std::size_t freeHolding = 0U;
			TcpIp::TcpMemoryTestAccess::Count(host, busy, holding, freeHolding);
			VHAL_CHECK_EQ(freeHolding, static_cast<std::size_t>(0U));
			VHAL_CHECK_EQ(allocator.live.size(), holding * pinnedBlocksPerBusySlot);
		}
	}

	// Held by design: the call that frees it is the last one of the run, and everything must be free after it.
	if (expected.slotFreeMs == neverMs) {
		if (run.accepted) {
			VHAL_CHECK_EQ(host.AbortTcp(run.handle), ResultStatus::ok);
			run.accepted = false;
		}

		if (run.listenerOpen) {
			VHAL_CHECK_EQ(host.CloseTcpListener(run.listener), ResultStatus::ok);
			run.listenerOpen = false;
		}
	}

	CheckBusy(host, 0U);
	if constexpr (FromAllocator) {
		VHAL_CHECK_EQ(allocator.live.size(), static_cast<std::size_t>(0U));
		VHAL_CHECK_EQ(allocator.invalidReleases, static_cast<std::size_t>(0U));
	}
}


// Every pair of the matrix, with the listener that has keep-alive and the one that has none.
template <typename HostType, bool FromAllocator>
static void RunMatrix() {
	for (std::size_t kindIndex = 0U; kindIndex < peerKindCount; kindIndex++) {
		for (std::size_t appIndex = 0U; appIndex < appKindCount; appIndex++) {
			LivenessPeer kind = static_cast<LivenessPeer>(kindIndex);
			LivenessApp app = static_cast<LivenessApp>(appIndex);
			RunPair<HostType, FromAllocator>(kind, app, keepAliveSettingMs);
			RunPair<HostType, FromAllocator>(kind, app, 0U);
		}
	}
}


int main() {
	RunMatrix<LivenessTableInterface, false>();
	RunMatrix<LivenessAllocatorInterface, true>();
	return VhalCheck::Finish("TestTcpServerLiveness");
}
