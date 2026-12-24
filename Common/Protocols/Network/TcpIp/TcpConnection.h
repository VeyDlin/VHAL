#pragma once
// One TCP connection of RFC 9293: its variables, the arrival of a segment (section 3.10.7), the choice of the next segment to send, its
// timers, and the calls of the application (sections 3.10.1 to 3.10.5). The connection knows nothing of the interface. It never sends: the
// interface asks NextSegment for the next segment, encodes it, sends it, and calls Sent once the link took it. Arrive returns the reset that
// an arrival can require, and the interface sends it at once, as TcpSegment::ResetFor does for a closed port.
//
// Sequence numbers are compared only through TcpSequence, and times only through Ticks, so the connection works across the wraps of both.
// The times that a caller gives (Arrive, RunTimers, NextSegment, Sent, Release, OpenActive) never go back: each one is at or after every time
// given before it, and the connection stores the times it is given. Ticks compares an elapsed time as an unsigned difference, so an earlier
// time given after a later stored one would read as an elapsed time of almost 2^32 ms and end a live connection at once.
// The send ring holds the bytes from the first unacknowledged one on. SYN and FIN take a place in the sequence and none in the ring: the
// ring starts at SND.UNA once the SYN is acknowledged, and at SND.UNA + 1 before that, and the FIN sits just after the last byte of the ring.
// Whether the SYN and the FIN were sent or acknowledged is kept in flags, never by a comparison with ISS.
//
// Our variables follow RFC 9293 section 3.3.1, with one change: sendMaximum is the highest sequence number sent so far, and SND.NXT goes back
// to SND.UNA after a time-out. An acknowledgment is checked against sendMaximum, and SND.NXT never stays before SND.UNA.
//
// The sender follows RFC 9293 section 3.8.6.2.1 with Fs = 1/2 and the Nagle rule of section 3.7.4 (unless noDelay). Every queued byte counts as
// pushed, since the application's Send carries no push flag. A zero window is probed (section 3.8.6.1): one byte at SND.UNA, at intervals that
// double. A small segment that the silly window rule holds back, with nothing outstanding, goes out when the probe timer expires (the override
// of rule 4), as ordinary text. The receiver follows section 3.8.6.2.2 with Fr = 1/2 and the delayed acknowledgment of section 3.8.6.3, which
// is due 200 ms after the first unacknowledged text. Keep-alive is RFC 1122 section 4.2.3.6. The congestion window is restarted after an idle
// time-out (RFC 5681 section 4.1).
//
// With TcpOutOfOrder, text beyond RCV.NXT is written ahead in the receive ring and kept as sorted ranges of sequence numbers, at most
// OutOfOrderRanges of them. RFC 9293 section 3.10.7.4 leaves that to the implementation. A segment that touches no range while the list is full
// is dropped, and its sender sends it again. The FIN beyond RCV.NXT is remembered once, and text beyond it is not written.
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/TcpIp/TcpCongestion.h>
#include <Protocols/Network/TcpIp/TcpRetransmitTimer.h>
#include <Protocols/Network/TcpIp/TcpSegment.h>
#include <Protocols/Network/TcpIp/TcpSequence.h>
#include <Protocols/Network/TcpIp/TcpSocket.h>
#include <Utilities/Buffer/RingBuffer.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <Utilities/Time/Ticks.h>
#include <array>
#include <cstddef>
#include <span>


namespace TcpIp {


// The out-of-order text of a connection with Capacity ranges: the ranges of sequence numbers [start, end) whose bytes are written ahead of RCV.NXT
// in the receive ring, sorted, with none touching another, and the FIN beyond RCV.NXT once it is remembered. A range has its bytes at the
// places that its sequence numbers give from RCV.NXT, which is the held end of the ring. Without ranges the state has no members.
template <std::size_t Capacity>
struct WrittenAhead {
	struct Range {
		uint32 start = 0U;
		uint32 end = 0U;
	};


	std::array<Range, Capacity> ranges{};
	std::size_t count = 0U;
	bool finSeen = false;
	uint32 finSequence = 0U;
};


template <>
struct WrittenAhead<0U> {
};


// The types and the constants that every TcpConnection, with or without out-of-order text, shares.
class TcpConnectionTypes {
public:
	// The smallest send segment size. A peer's MSS option below this is taken as this, and the interface refuses a connection whose link or buffer
	// gives less. This departs from RFC 9293 section 3.7.1, which gives no floor, on purpose: a smaller size would let a peer make us send one
	// byte per segment.
	static constexpr uint16 minimumSegmentBytes = 64U;


	// The limits of the connection, from the builder: the smallest retransmission timeout (RFC 6298 section 2.4), the maximum segment lifetime
	// (RFC 9293 section 3.4.2, 2 MSL is the TIME-WAIT time), and the time without progress after which a connection gives up (RFC 1122
	// section 4.2.3.5).
	struct TcpLimits {
		uint32 minimumRetransmitMs = 1000U;
		uint32 maximumSegmentLifetimeMs = 30000U;
		uint32 giveUpMs = 100000U;

		// The largest segment that we send. The interface gives the smaller of the link's MTU less 40 and the transmit buffer less 54, so that a
		// peer's MSS option cannot make a segment that the link or the buffer refuses (RFC 9293 section 3.7.1).
		uint16 maximumSendSegmentBytes = 1460U;
	};


	// The next segment: its header, the place of its data in the send ring, its length, and whether it is a retransmission. The header has no
	// data: CopyData copies the bytes, and the header is encoded with EncodeHeader. A probe is one byte at SND.UNA, and a keep-alive is an
	// empty segment at SND.NXT - 1; both are flagged, so Sent can tell them from the other segments.
	struct TcpOutgoing {
		TcpSegment header;
		uint32 dataOffset = 0U;
		uint16 dataLength = 0U;
		bool retransmission = false;
		bool probe = false;
		bool keepAlive = false;
	};
};


// The connection with OutOfOrderRanges ranges of text written ahead of RCV.NXT (TcpOutOfOrder in the builder). With 0 it is the connection of
// the builder without that option, TcpConnection, and it has no member and no code for the ranges. See the comment of the class for the rest.
template <std::size_t OutOfOrderRanges>
class BasicTcpConnection : public TcpConnectionTypes {
	static_assert(OutOfOrderRanges <= 16U, "TcpIp: a connection keeps at most 16 out-of-order ranges, the builder's limit");


private:
	using Ring = RingBuffer<uint8, CapacityFromSpan, Memory::External, RingAccess::callerLocked>;

	// The segment size without an MSS option (RFC 9293 section 3.7.1).
	static constexpr uint16 defaultSegmentBytes = 536U;

	// The largest window that the 16-bit field of the header carries: the window scale is not used.
	static constexpr uint32 windowMaximum = 65535U;

	// Challenge ACKs and the ACKs of unacceptable segments without text share one limit: 10 in 5 seconds (RFC 5961 section 7).
	static constexpr uint32 challengeLimit = 10U;
	static constexpr uint32 challengeIntervalMs = 5000U;

	// The delayed acknowledgment is due this long after the first unacknowledged text (RFC 9293 section 3.8.6.3, at most 0.5 s).
	static constexpr uint32 delayedAckMs = 200U;

	// The keep-alives after the first one are sent this far apart (RFC 1122 section 4.2.3.6 leaves the interval to the implementation).
	static constexpr uint32 keepAliveIntervalMs = 10000U;

	// The duplicate ACKs owed for the gap segments are counted up to this value.
	static constexpr uint8 duplicateAcknowledgmentsCap = 255U;

	Ring sendRing{ std::span<uint8>() };
	Ring receiveRing{ std::span<uint8>() };
	TcpState state = TcpState::closed;
	ResultStatus error = ResultStatus::ok;
	ResultStatus softError = ResultStatus::ok;
	Endpoint ownEndpoint;
	Endpoint peerEndpoint;
	TcpSocketSettings settings;
	TcpLimits limits;
	TcpRetransmitTimer timer;
	TcpCongestion congestion;
	uint16 ownSegmentSize = defaultSegmentBytes;
	uint16 sendSegmentBytes = defaultSegmentBytes;

	// The send sequence space (RFC 9293 section 3.3.1).
	uint32 iss = 0U;
	uint32 sndUna = 0U;
	uint32 sndNxt = 0U;
	uint32 sendMaximum = 0U;
	uint32 sndWnd = 0U;
	uint32 sndWl1 = 0U;
	uint32 sndWl2 = 0U;
	uint32 maxSndWnd = 0U;
	bool synSent = false;
	bool synAcknowledged = false;
	bool finRequested = false;
	bool passiveOpen = false;
	uint32 finSequence = 0U;

	// The receive sequence space (RFC 9293 section 3.3.1). receiveEdge is RCV.NXT + RCV.WND: it never moves back (RFC 9293 section 3.8.6.2.2).
	uint32 rcvNxt = 0U;
	uint32 receiveEdge = 0U;
	uint32 lastAcknowledgedWindow = 0U;
	uint8 duplicateAcknowledgmentsOwed = 0U;
	bool ackPending = false;
	bool delayedAckArmed = false;
	uint32 delayedAckDueMs = 0U;
	bool gapSeen = false;
	bool peerFinTaken = false;

	// The out-of-order text (TcpOutOfOrder): the ranges written ahead of RCV.NXT and the FIN beyond it. Empty without the option.
	[[no_unique_address]] WrittenAhead<OutOfOrderRanges> writtenAhead{};

	// The retransmission timer. While probing is set, the timer is the probe timer: its expiry is not a loss and does not back off the
	// retransmission time-out. probeIntervalMs is the wait to the next probe, which starts at the time-out and doubles up to the largest
	// time-out (RFC 9293 section 3.8.6.1, SHLD-30). probeNeeded asks for the one-byte probe at SND.UNA, and overrideDue asks for the text
	// that the silly window rule holds back (RFC 9293 section 3.8.6.2.1, rule 4). Both are set by the expiry and cleared when they are sent.
	bool retransmitArmed = false;
	bool probing = false;
	bool probeNeeded = false;
	bool overrideDue = false;
	uint32 probeIntervalMs = 0U;
	uint32 retransmitDueMs = 0U;

	// The clocks: progressMs starts the give-up time (RFC 1122 section 4.2.3.5), openedMs the connect timeout, lastArrivalMs the keep-alive,
	// lastTextSentMs the idle restart, timeWaitStartMs the TIME-WAIT time, and finWait2StartMs the FIN-WAIT-2 limit of a released socket.
	uint32 progressMs = 0U;
	uint32 openedMs = 0U;
	uint32 lastArrivalMs = 0U;
	uint32 lastTextSentMs = 0U;
	uint32 timeWaitStartMs = 0U;
	uint32 finWait2StartMs = 0U;

	// The round-trip timing of one segment at a time (RFC 6298 section 3).
	bool timing = false;
	uint32 timedEnd = 0U;
	uint32 timedStartMs = 0U;
	bool segmentTimedOut = false;
	bool synRetransmitted = false;
	bool recoveryTimerRestarted = false;

	// The keep-alive: keepAliveNeeded asks for one, keepAliveOutstanding is set while the peer has not answered since the first one, which was
	// sent at keepAliveFirstMs.
	bool keepAliveNeeded = false;
	bool keepAliveOutstanding = false;
	uint32 keepAliveFirstMs = 0U;
	uint32 keepAliveSentMs = 0U;

	// The challenge ACKs of the current interval (RFC 5961 section 7).
	uint32 challengeWindowStartMs = 0U;
	uint32 challengesInWindow = 0U;

	// The close by the application: released is set by Release. resetPending holds a RST that NextSegment gives once. The RST is best effort: the
	// interface calls Sent for it also when the link refused it, and Sent closes the connection, so no slot waits for it.
	bool released = false;
	bool resetPending = false;

	// The sequence number of the pending RST. It is read when the RST is decided, before Close clears the probe that AcknowledgmentSequence
	// reads (RFC 9293 section 3.10.5).
	uint32 resetSequence = 0U;


public:
	// Gives the connection its two rings. Both rings must be empty, which they are once Clear has been called on a closed connection; Attach
	// clears them itself, so a slot that is reused with new memory starts empty.
	void Attach(std::span<uint8> sendMemory, std::span<uint8> receiveMemory) {
		sendRing.Clear();
		receiveRing.Clear();
		sendRing.Rebind(sendMemory);
		receiveRing.Rebind(receiveMemory);
	}


	// The active open (RFC 9293 section 3.10.1). The connection is in SYN-SENT, and the next NextSegment gives the SYN with the initial
	// sequence number, the MSS option of segmentSize, and the time of the open. The rings are not cleared, so what Send put into the send ring in
	// SYN-SENT goes out after the handshake. Send refuses in the closed state, so nothing is queued before this call.
	// segmentSize is the largest segment that we receive, and the send segment size is the peer's MSS option once the SYN,ACK arrives.
	void OpenActive(Endpoint local, Endpoint remote, uint32 initialSequence, uint16 segmentSize, const TcpSocketSettings& socketSettings, const TcpLimits& connectionLimits, uint32 now) {
		state = TcpState::synSent;
		error = ResultStatus::ok;
		softError = ResultStatus::ok;
		ownEndpoint = local;
		peerEndpoint = remote;
		settings = socketSettings;
		limits = connectionLimits;
		ownSegmentSize = segmentSize;
		sendSegmentBytes = connectionLimits.maximumSendSegmentBytes < defaultSegmentBytes ? connectionLimits.maximumSendSegmentBytes : defaultSegmentBytes;
		iss = initialSequence;
		sndUna = iss;
		sndNxt = iss;
		sendMaximum = iss;
		sndWnd = 0U;
		sndWl1 = 0U;
		sndWl2 = 0U;
		maxSndWnd = 0U;
		synSent = false;
		synAcknowledged = false;
		finRequested = false;
		finSequence = 0U;
		passiveOpen = false;
		rcvNxt = 0U;
		receiveEdge = 0U;
		lastAcknowledgedWindow = 0U;
		duplicateAcknowledgmentsOwed = 0U;
		ackPending = false;
		delayedAckArmed = false;
		delayedAckDueMs = 0U;
		gapSeen = false;
		peerFinTaken = false;
		ForgetWrittenAhead();
		retransmitArmed = false;
		probing = false;
		probeNeeded = false;
		overrideDue = false;
		probeIntervalMs = 0U;
		retransmitDueMs = 0U;
		progressMs = now;
		openedMs = now;
		lastArrivalMs = now;
		lastTextSentMs = now;
		timeWaitStartMs = now;
		finWait2StartMs = now;
		timing = false;
		timedEnd = 0U;
		timedStartMs = 0U;
		segmentTimedOut = false;
		synRetransmitted = false;
		recoveryTimerRestarted = false;
		keepAliveNeeded = false;
		keepAliveOutstanding = false;
		keepAliveFirstMs = 0U;
		keepAliveSentMs = 0U;
		challengeWindowStartMs = now;
		challengesInWindow = 0U;
		released = false;
		resetPending = false;
		timer.Reset(limits.minimumRetransmitMs);
		congestion.Reset(segmentSize, iss, false);
	}


	// The passive open (RFC 9293 section 3.10.1, LISTEN, and section 3.10.7.2, the SYN): the connection takes the SYN that a listener accepted and
	// goes to SYN-RECEIVED. It is opened as an active one, with OpenActive, and then the SYN is taken. The SYN,ACK goes out at the next
	// NextSegment, with the initial sequence number and the MSS option of segmentSize. The text in the SYN is not queued, as in the simultaneous
	// open. socketSettings.connectTimeoutMs is the handshake time-out of the listener. A RST in SYN-RECEIVED ends a passive connection without an
	// error, since the connection then returns to LISTEN (Arrive).
	void OpenPassive(
		Endpoint local,
		Endpoint remote,
		uint32 initialSequence,
		const TcpSegment& syn,
		uint16 segmentSize,
		const TcpSocketSettings& socketSettings,
		const TcpLimits& connectionLimits,
		uint32 now)
	{
		OpenActive(local, remote, initialSequence, segmentSize, socketSettings, connectionLimits, now);
		passiveOpen = true;
		rcvNxt = syn.sequence + 1U;
		UsePeerSegmentSize(syn.maximumSegmentSize);
		receiveEdge = rcvNxt + OfferedWindow();
		sndWnd = syn.window;
		if (sndWnd > maxSndWnd) {
			maxSndWnd = sndWnd;
		}

		state = TcpState::synReceived;
		sndNxt = sndUna;
		sndWl1 = syn.sequence;
		sndWl2 = iss;
	}


	// The arrival of a segment from the peer, at time now (RFC 9293 section 3.10.7). Returns true when a reset is due in answer, and then
	// reset holds it; the interface sends it at once and does not wait for NextSegment. The rules are checked in the order of the RFC, and
	// each one that the RFC leaves to the implementation is noted where it is. Only a segment that passes the sequence check starts or
	// restarts a timer (the give-up time, the keep-alive, TIME-WAIT).
	bool Arrive(const TcpSegment& segment, uint32 now, TcpSegment& reset) {
		if (state == TcpState::closed) {
			if (segment.Has(TcpSegment::flagReset)) {
				return false;
			}

			return TcpSegment::ResetFor(segment, reset);
		}

		if (state == TcpState::synSent) {
			return ArriveSynSent(segment, now, reset);
		}

		return ArriveSynchronized(segment, now, reset);
	}


	// The timers at time now, in this order: the TIME-WAIT time and the FIN-WAIT-2 limit of a released socket, the connect timeout of the
	// handshake, the give-up time, the keep-alive, the idle restart of the window, the arming of the probe, and the expiry of the timer. The
	// interface calls this before NextSegment in each pass.
	void RunTimers(uint32 now) {
		uint32 twoMsl = limits.maximumSegmentLifetimeMs * 2U;
		if (state == TcpState::timeWait) {
			if (Ticks::Elapsed(now, timeWaitStartMs, twoMsl)) {
				Close();
			}

			return;
		}

		if (state == TcpState::finWait2 && released) {
			if (Ticks::Elapsed(now, finWait2StartMs, twoMsl)) {
				Close();
			}

			return;
		}

		if (state == TcpState::synSent || state == TcpState::synReceived) {
			if (Ticks::Elapsed(now, openedMs, settings.connectTimeoutMs)) {
				Abandon(TimeoutFailure());
				return;
			}

			if (retransmitArmed && Ticks::Reached(now, retransmitDueMs)) {
				TimeOut(now, true);
			}

			return;
		}

		if (state == TcpState::closed) {
			return;
		}

		// A released connection that waits for its FIN to be acknowledged ends at the give-up time, whether or not a timer runs: with a link that
		// refuses every frame nothing is ever outstanding (RFC 9293 section 3.8.6.1, resource management).
		bool releasedAwaitingFin = released && (state == TcpState::finWait1 || state == TcpState::closing || state == TcpState::lastAck);
		if ((retransmitArmed || releasedAwaitingFin) && Ticks::Elapsed(now, progressMs, limits.giveUpMs)) {
			GiveUp();
			return;
		}

		RunKeepAlive(now);
		if (state == TcpState::closed) {
			return;
		}

		RunIdle(now);
		ArmProbe(now);
		if (retransmitArmed && Ticks::Reached(now, retransmitDueMs)) {
			TimeOut(now, false);
		}
	}


	// The milliseconds from now to the next deadline of this connection, as RunTimers and NextSegment would act on it, or Ticks::NoDeadline when
	// nothing of the connection is due by a clock. The deadlines are the times at which a call changes the connection, and only those: a condition
	// that a frame or a call of the application changes has no deadline, since the thread polls for those. A segment that NextSegment gives is
	// due now, and the result is 0, unless outputHeld is true: then the segment waits for a reason outside the connection (the ARP reply of its next
	// hop, or a link that is down), and the connection's timers alone count. A result of 0 from a timer that has passed is the same as a due segment.
	// The times, in the order of RunTimers and NextSegment:
	// - TIME-WAIT: start + 2 MSL (RunTimers). A released connection in FIN-WAIT-2: its start + 2 MSL.
	// - SYN-SENT and SYN-RECEIVED: openedMs + connect timeout, and the retransmission time when it is armed (the handshake time-out).
	// - Otherwise, when the retransmission timer is armed, or a released connection waits for its FIN: progressMs + give-up time.
	// - The keep-alive: when none is outstanding and nothing is in flight, lastArrivalMs + keep-alive time; when one is outstanding, its first
	//   time + give-up time, and while none is due, the time of the last one + the keep-alive interval.
	// - The delayed ACK: delayedAckDueMs, when it is armed and the output is not held (AcknowledgmentOwed). A held ACK is owed from its time, and it is
	//   sent by the first poll that the hold lets through, so it has no time of its own while the hold lasts.
	// - The retransmission timer: retransmitDueMs, when it is armed (the probe timer and the time-out, TimeOut).
	// The idle restart of the window (RunIdle) has no time here. It changes the window only while text waits with nothing in flight, and the
	// window is read only by a send or by an acknowledgment that acknowledges new data; both come after the timers of the same call, so a poll
	// at the restart's time would change no frame.
	// The probe timer has no time of its own: ArmProbe starts it within the same call, so it is in the retransmission timer. Nagle and a full flight
	// hold their text until an acknowledgment, and an acknowledgment is a frame; while the text waits the retransmission timer is armed, so these
	// are counted with it. A closed window is probed by the same timer.
	uint32 MillisecondsToDeadline(uint32 now, bool outputHeld) const {
		TcpOutgoing outgoing;
		if (!outputHeld && NextSegment(now, outgoing)) {
			return 0U;
		}

		uint32 next = Ticks::NoDeadline;
		uint32 twoMsl = limits.maximumSegmentLifetimeMs * 2U;
		if (state == TcpState::closed) {
			return next;
		}

		if (state == TcpState::timeWait) {
			return Ticks::UntilElapsed(now, timeWaitStartMs, twoMsl);
		}

		if (state == TcpState::finWait2 && released) {
			return Ticks::UntilElapsed(now, finWait2StartMs, twoMsl);
		}

		if (state == TcpState::synSent || state == TcpState::synReceived) {
			next = Ticks::UntilElapsed(now, openedMs, settings.connectTimeoutMs);
			if (retransmitArmed) {
				next = Ticks::Sooner(next, Ticks::UntilReached(now, retransmitDueMs));
			}

			return next;
		}

		bool releasedAwaitingFin = released && (state == TcpState::finWait1 || state == TcpState::closing || state == TcpState::lastAck);
		if (retransmitArmed || releasedAwaitingFin) {
			next = Ticks::Sooner(next, Ticks::UntilElapsed(now, progressMs, limits.giveUpMs));
		}

		next = Ticks::Sooner(next, KeepAliveDeadline(now));
		if (delayedAckArmed && !outputHeld) {
			next = Ticks::Sooner(next, Ticks::UntilReached(now, delayedAckDueMs));
		}

		if (retransmitArmed) {
			next = Ticks::Sooner(next, Ticks::UntilReached(now, retransmitDueMs));
		}

		return next;
	}


	// The next segment to send, if one is due (RFC 9293 section 3.10.7 is the receiver's side; the sender's order is ours). The order is: a
	// pending reset, the SYN, the SYN,ACK, one segment at SND.UNA when the congestion control asks for a fast retransmit, the text from SND.NXT
	// that the window and the Nagle and silly window rules allow, the FIN, the probe, a keep-alive, and an ACK when one is owed. Returns false
	// when nothing is due. The call changes nothing: Sent does.
	bool NextSegment(uint32 now, TcpOutgoing& outgoing) const {
		outgoing = TcpOutgoing();
		if (resetPending) {
			outgoing.header = ResetSegment(resetSequence);
			return true;
		}

		if (state == TcpState::closed) {
			return false;
		}

		if (state == TcpState::synSent) {
			if (FlightSize() != 0U) {
				return false;
			}

			outgoing.header = Header(TcpSegment::flagSyn, iss);
			outgoing.header.maximumSegmentSize = ownSegmentSize;
			outgoing.retransmission = synSent;
			return true;
		}

		if (state == TcpState::synReceived && FlightSize() == 0U) {
			outgoing.header = Header(static_cast<uint8>(TcpSegment::flagSyn | TcpSegment::flagAcknowledge), iss);
			outgoing.header.maximumSegmentSize = ownSegmentSize;
			outgoing.retransmission = synSent;
			return true;
		}

		// The duplicate ACK of a gap segment goes before our own text: the peer counts only an ACK without data (RFC 5681 section 2, condition b),
		// and RFC 5681 section 4.2 asks for it at once.
		if (duplicateAcknowledgmentsOwed > 0U) {
			outgoing.header = Header(TcpSegment::flagAcknowledge, AcknowledgmentSequence());
			return true;
		}

		if (SendingAllowed()) {
			if (NextRetransmission(outgoing) || NextText(outgoing) || NextFin(outgoing) || NextProbe(outgoing)) {
				return true;
			}
		}

		if (keepAliveNeeded) {
			outgoing.header = Header(TcpSegment::flagAcknowledge, sndNxt - 1U);
			outgoing.keepAlive = true;
			return true;
		}

		if (AcknowledgmentOwed(now)) {
			outgoing.header = Header(TcpSegment::flagAcknowledge, AcknowledgmentSequence());
			return true;
		}

		return false;
	}


	// The interface has sent the segment that NextSegment gave, and the link took it. This moves SND.NXT, sendMaximum and the timers, and it
	// starts the round-trip timing of new data. A reset that was sent closes the connection.
	void Sent(const TcpOutgoing& outgoing, uint32 now) {
		const TcpSegment& header = outgoing.header;
		if (header.Has(TcpSegment::flagReset)) {
			resetPending = false;
			Close();
			return;
		}

		if (header.Has(TcpSegment::flagAcknowledge)) {
			ackPending = false;
			delayedAckArmed = false;
		}

		if (outgoing.keepAlive) {
			keepAliveNeeded = false;
			keepAliveSentMs = now;
			return;
		}

		if (outgoing.probe) {
			probeNeeded = false;
			probing = true;
			uint32 probeEnd = header.sequence + 1U;
			if (TcpSequence::Before(sendMaximum, probeEnd)) {
				sendMaximum = probeEnd;
			}

			if (!retransmitArmed) {
				RestartRetransmit(now);
			}

			return;
		}

		uint32 length = static_cast<uint32>(outgoing.dataLength);
		if (header.Has(TcpSegment::flagSyn)) {
			length++;
			synSent = true;
		}

		if (header.Has(TcpSegment::flagFin)) {
			length++;
		}

		if (length == 0U) {
			if (header.Has(TcpSegment::flagAcknowledge) && duplicateAcknowledgmentsOwed > 0U) {
				duplicateAcknowledgmentsOwed--;
			}

			return;
		}

		// Text that goes out while the probe timer runs restarts the retransmission timer with the present time-out (RFC 9293 section 3.8.6.1):
		// the probes have not backed it off.
		bool afterProbe = probing && outgoing.dataLength > 0U;
		if (outgoing.dataLength > 0U) {
			probeNeeded = false;
			probing = false;
			overrideDue = false;
			lastTextSentMs = now;
		}

		uint32 end = header.sequence + length;
		if (header.sequence == sndUna && congestion.RetransmitRequested()) {
			congestion.RetransmitDone();
		}

		if (outgoing.retransmission) {
			timing = false;
		} else if (!timing) {
			timing = true;
			timedEnd = end;
			timedStartMs = now;
		}

		if (outgoing.dataLength > 0U && !outgoing.retransmission && synRetransmitted) {
			timer.HandshakeAfterTimeout();
			synRetransmitted = false;
		}

		bool wasOutstanding = sendMaximum != sndUna;
		if (TcpSequence::Before(sndNxt, end)) {
			sndNxt = end;
		}

		if (TcpSequence::Before(sendMaximum, end)) {
			sendMaximum = end;
		}

		if (!wasOutstanding && sendMaximum != sndUna) {
			progressMs = now;
		}

		if ((!retransmitArmed || afterProbe) && sendMaximum != sndUna) {
			RestartRetransmit(now);
		}
	}


	// Copies the data of a segment from the send ring into out, and returns the number of bytes copied. The data is read from dataOffset and
	// stays in the ring until it is acknowledged. The count equals dataLength when out holds that many bytes and the ring holds the data; the
	// tests check it.
	uint32 CopyData(const TcpOutgoing& outgoing, std::span<uint8> out) const {
		uint32 wanted = static_cast<uint32>(outgoing.dataLength);
		if (out.size() < wanted) {
			wanted = static_cast<uint32>(out.size());
		}

		if (wanted == 0U) {
			return 0U;
		}

		return sendRing.PeekMultiple(out.data(), static_cast<uint16>(wanted), static_cast<uint16>(outgoing.dataOffset));
	}


	// SEND (RFC 9293 section 3.10.2): queues data in the send ring, in any state before the close. Returns the number of bytes accepted. A
	// full ring accepts nothing and returns busy. After the close, or after a failure, the call fails with the stored error or
	// connectionClosed.
	Result<uint32> Send(std::span<const uint8> data) {
		if (error != ResultStatus::ok) {
			return error;
		}

		if (state == TcpState::closed || finRequested) {
			return ResultStatus::connectionClosed;
		}

		if (data.empty()) {
			return 0U;
		}

		uint16 accepted = sendRing.Push(data);
		if (accepted == 0U) {
			return ResultStatus::busy;
		}

		return static_cast<uint32>(accepted);
	}


	// RECEIVE (RFC 9293 section 3.10.3): takes the bytes of the receive ring. The bytes come first, also after a reset. Without bytes, the
	// stored error is returned, then connectionClosed after the peer's FIN or in the closed state, and timeout when nothing has come yet.
	// Taking bytes can open the window, and then an ACK is owed when the window grew enough (RFC 9293 section 3.8.6.2.2).
	Result<uint32> Receive(std::span<uint8> out) {
		uint16 popped = receiveRing.Pop(out);
		if (popped > 0U) {
			OfferWindowUpdate();
			return static_cast<uint32>(popped);
		}

		if (error != ResultStatus::ok) {
			return error;
		}

		if (peerFinTaken || state == TcpState::closed) {
			return ResultStatus::connectionClosed;
		}

		return ResultStatus::timeout;
	}


	// CLOSE of the send side (RFC 9293 section 3.10.4): the FIN follows the queued data. In SYN-SENT the connection is deleted, which the
	// call does at once. Returns ok when the close is in place, the stored error after a failure, and connectionClosed in the closed state.
	ResultStatus ShutdownSend() {
		if (error != ResultStatus::ok) {
			return error;
		}

		if (state == TcpState::closed) {
			return ResultStatus::connectionClosed;
		}

		if (state == TcpState::synSent) {
			Close();
			return ResultStatus::ok;
		}

		QueueFin();
		return ResultStatus::ok;
	}


	// The application lets the handle go. Unread received bytes are lost, so the connection is closed at once and a RST is kept pending: the
	// next NextSegment gives it, once (RFC 1122 section 4.2.2.13, RFC 2525 section 2.17). Otherwise the close is queued as in ShutdownSend.
	// From then on the connection is released: after it has gone to FIN-WAIT-2, it is closed 2 MSL after the later of that entry and this
	// call, whatever arrives.
	void Release(uint32 now) {
		if (state == TcpState::closed) {
			return;
		}

		released = true;
		ForgetWrittenAhead();
		finWait2StartMs = now;
		if (state == TcpState::synSent) {
			Close();
			return;
		}

		bool unread = !receiveRing.IsEmpty();
		if (unread) {
			sendRing.Clear();
			resetSequence = AcknowledgmentSequence();
			Close();
			resetPending = true;
			return;
		}

		if (sendMaximum == sndUna) {
			progressMs = now;
		}

		QueueFin();
	}


	// ABORT (RFC 9293 section 3.10.5): in the states with a connection the reset is returned, and the connection is closed at once. In
	// SYN-SENT no reset is sent, since the peer has no connection to tear down. In CLOSING and LAST-ACK the RFC sends none, but this class sends
	// one while text is in the send ring, since that text was never acknowledged and the application must learn that it was lost. Returns true
	// when reset holds the RST to send.
	bool Abort(TcpSegment& reset) {
		if (state == TcpState::synSent) {
			Close();
			return false;
		}

		bool sends = state == TcpState::synReceived || state == TcpState::established || state == TcpState::finWait1 || state == TcpState::finWait2 || state == TcpState::closeWait;
		bool losesText = (state == TcpState::closing || state == TcpState::lastAck) && !sendRing.IsEmpty();
		if (sends || losesText) {
			reset = ResetSegment(AcknowledgmentSequence());
			Abandon(ResultStatus::connectionReset);
			return true;
		}

		Close();
		return false;
	}


	// Fails the connection at once, with nothing sent: the error is kept for the application, and the send ring is dropped. A connection that
	// already failed keeps its first error.
	void Fail(ResultStatus failure) {
		if (state == TcpState::closed && error != ResultStatus::ok) {
			return;
		}

		Abandon(failure);
	}


	// A soft error (RFC 1122 section 4.2.3.9): stored, and reported only when the connection then gives up. The first one is kept, and it is
	// forgotten when SND.UNA moves, since the connection has then recovered.
	void SoftError(ResultStatus failure) {
		if (state != TcpState::closed && softError == ResultStatus::ok) {
			softError = failure;
		}
	}


	// The path MTU changed (RFC 1191 section 6.4): the send segment size becomes segmentSize when it is smaller. SND.NXT goes back to SND.UNA,
	// so the data is sent again in smaller segments. No loss is counted, and the timer is not backed off. Before the connection is established
	// the size is the peer's MSS option, so nothing changes.
	void LowerSegmentSize(uint16 segmentSize) {
		if (!SendingAllowed()) {
			return;
		}

		uint16 size = segmentSize < minimumSegmentBytes ? minimumSegmentBytes : segmentSize;
		if (size >= sendSegmentBytes) {
			return;
		}

		sendSegmentBytes = size;
		sndNxt = sndUna;
		congestion.SegmentSizeChanged(size);
	}


	TcpState State() const {
		return state;
	}


	// SND.NXT and RCV.NXT, for the TIME-WAIT table that takes the connection over (TcpTimeWaitTable.h).
	uint32 SendNext() const {
		return sndNxt;
	}


	uint32 ReceiveNext() const {
		return rcvNxt;
	}


	// The right edge of the window that we advertised last: RCV.NXT + RCV.WND.
	uint32 ReceiveEdge() const {
		return receiveEdge;
	}


	// The size of the send ring in bytes. The interface bounds the segments of one call by it, so a ring of any size makes progress.
	uint32 SendCapacity() const {
		return sendRing.MaxSize();
	}


	// The start of the time that the table continues: the start of TIME-WAIT, or of FIN-WAIT-2 for a released connection.
	uint32 WaitStartMs() const {
		return state == TcpState::finWait2 ? finWait2StartMs : timeWaitStartMs;
	}


	// True for a released connection in FIN-WAIT-2: the peer's FIN is the only thing it still waits for.
	bool ReleasedInFinWait2() const {
		return released && state == TcpState::finWait2;
	}


	// The TIME-WAIT table has taken over the end of the connection, so the connection closes without output. Its last output must be out first.
	void EndInTable() {
		Close();
	}


	// True when a RST waits for NextSegment: after a Release with unread bytes the connection is closed, and the RST is given once. The slot of
	// the connection stays busy until Sent has taken the RST (TcpConnectionTable.h).
	bool ResetPending() const {
		return resetPending;
	}


	// True when the sequence number of a segment quoted in an ICMP error lies in flight, SND.UNA <= SEQ < sendMaximum (RFC 5927 section 4.1).
	// The bound is sendMaximum and not SND.NXT: a time-out sets SND.NXT back to SND.UNA, and the segments sent before it are still in flight.
	bool QuotedSequenceInFlight(uint32 sequence) const {
		return TcpSequence::AtOrBefore(sndUna, sequence) && TcpSequence::Before(sequence, sendMaximum);
	}


	TcpStatus Status() const {
		TcpStatus status;
		status.state = state;
		status.error = error;
		status.readable = receiveRing.Size();
		if (error == ResultStatus::ok && state != TcpState::closed && !finRequested) {
			status.writable = sendRing.GetFreeSpace();
		}

		status.peerClosed = peerFinTaken;
		status.peer = peerEndpoint;
		status.localPort = ownEndpoint.port;
		return status;
	}


private:
	// The SYN-SENT rules of RFC 9293 section 3.10.7.3: the ACK, the RST, the SYN. The ACK and the RST are checked first, the SYN last.
	bool ArriveSynSent(const TcpSegment& segment, uint32 now, TcpSegment& reset) {
		bool acknowledged = segment.Has(TcpSegment::flagAcknowledge);
		if (acknowledged && !AcknowledgesSyn(segment.acknowledgment)) {
			return TcpSegment::ResetFor(segment, reset);
		}

		if (segment.Has(TcpSegment::flagReset)) {
			if (acknowledged) {
				Abandon(ResultStatus::connectionRefused);
			}

			return false;
		}

		if (!segment.Has(TcpSegment::flagSyn)) {
			return false;
		}

		lastArrivalMs = now;
		rcvNxt = segment.sequence + 1U;
		UsePeerSegmentSize(segment.maximumSegmentSize);
		receiveEdge = rcvNxt + OfferedWindow();
		sndWnd = segment.window;
		if (sndWnd > maxSndWnd) {
			maxSndWnd = sndWnd;
		}

		// A SYN without an ACK (the simultaneous open): RFC 9293 section 3.10.7.3, fifth step, queues the text of the segment. Here the text is not
		// queued, and that departs from the RFC on purpose. The peer keeps the text in its send ring until its SYN is acknowledged, and it sends
		// the text again then, so the departure costs one retransmission by the peer.
		if (!acknowledged) {
			state = TcpState::synReceived;
			sndNxt = sndUna;
			sndWl1 = segment.sequence;
			sndWl2 = iss;
			return false;
		}

		state = TcpState::established;
		sndWl1 = segment.sequence;
		sndWl2 = segment.acknowledgment;
		ProcessAcknowledgment(segment, now);
		ackPending = true;
		return ProcessText(segment, segment.sequence + 1U, now, reset);
	}


	// The rules of RFC 9293 section 3.10.7.4 for the states after the SYN-SENT: the sequence check, the RST, the SYN, the ACK, the text and the FIN.
	bool ArriveSynchronized(const TcpSegment& segment, uint32 now, TcpSegment& reset) {
		// The sequence check (RFC 9293 section 3.10.7.4, first step): an unacceptable segment is answered with an ACK, unless it carries RST.
		// Only the retransmission of the remote FIN restarts TIME-WAIT among the unacceptable segments (the TIME-WAIT paragraph of the same
		// step). A released socket does not restart it, so a peer cannot keep the slot for ever.
		if (!Acceptable(segment)) {
			if (state == TcpState::timeWait && !released && segment.Has(TcpSegment::flagFin) && segment.sequence + segment.SequenceLength() - 1U == rcvNxt - 1U) {
				timeWaitStartMs = now;
			}

			if (!segment.Has(TcpSegment::flagReset)) {
				ReplyAcknowledgment(segment, now);
			}

			return false;
		}

		lastArrivalMs = now;
		keepAliveOutstanding = false;
		keepAliveNeeded = false;

		// The RST (RFC 9293 section 3.10.7.4, second step, with the checks of RFC 5961 section 3). Only the exact RCV.NXT resets the connection,
		// and a RST inside the window that is not exact gets a challenge ACK. An active open in SYN-RECEIVED is refused (RFC 9293 3.10.7.4).
		if (segment.Has(TcpSegment::flagReset)) {
			if (segment.sequence != rcvNxt) {
				if (AllowChallengeAck(now)) {
					ackPending = true;
				}

				return false;
			}

			// The RST of CLOSING, LAST-ACK and TIME-WAIT closes the connection without an error (RFC 9293 section 3.10.7.4, second step), when the
			// send ring is empty. Text still in the ring was never acknowledged, so it was lost, and the application learns of it with connectionReset.
			// A passive open goes back to LISTEN (RFC 9293 section 3.10.7.4): the connection ends with no error, and nobody is told. Its send ring is
			// empty, since the application has no handle until the connection is accepted. An active one is refused.
			bool nearlyDone = state == TcpState::closing || state == TcpState::lastAck || state == TcpState::timeWait || (state == TcpState::synReceived && passiveOpen);
			if (state == TcpState::synReceived && !passiveOpen) {
				Abandon(ResultStatus::connectionRefused);
			} else if (nearlyDone && sendRing.Size() == 0U) {
				Close();
			} else {
				Abandon(ResultStatus::connectionReset);
			}

			return false;
		}

		// The SYN (RFC 9293 section 3.10.7.4, fourth step). A passive open in SYN-RECEIVED goes back to LISTEN: the connection ends, nobody is told and
		// nothing is sent, and the peer's retry opens a new one. In the other states the SYN is answered with a challenge ACK (RFC 5961 section 4).
		if (segment.Has(TcpSegment::flagSyn)) {
			if (state == TcpState::synReceived && passiveOpen) {
				Close();
			} else if (AllowChallengeAck(now)) {
				ackPending = true;
			}

			return false;
		}

		if (!segment.Has(TcpSegment::flagAcknowledge)) {
			return false;
		}

		// The ACK range of RFC 5961 section 5: an ACK outside (SND.UNA - MAX.SND.WND, sendMaximum] is answered with an ACK and dropped.
		if (!AckInRange(segment.acknowledgment)) {
			ReplyAcknowledgment(segment, now);
			return false;
		}

		// SYN-RECEIVED (RFC 9293 section 3.10.7.4, fifth step): an ACK that acknowledges our SYN establishes the connection, and any other ACK
		// gets a reset with the ACK as its sequence number.
		if (state == TcpState::synReceived) {
			if (!AcknowledgesSyn(segment.acknowledgment)) {
				return TcpSegment::ResetFor(segment, reset);
			}

			sndWnd = segment.window;
			sndWl1 = segment.sequence;
			sndWl2 = segment.acknowledgment;
			if (sndWnd > maxSndWnd) {
				maxSndWnd = sndWnd;
			}

			state = finRequested ? TcpState::finWait1 : TcpState::established;
		}

		if (!ProcessAcknowledgment(segment, now)) {
			return false;
		}

		return ProcessText(segment, segment.sequence, now, reset);
	}


	// The ACK processing of RFC 9293 section 3.10.7.4, fifth step, with the duplicate ACK of RFC 5681 section 2 and the window update of
	// section 3.10.7.4. Returns false when the acknowledgment closes the connection (LAST-ACK), and then nothing else of the segment is read.
	// The give-up time restarts at an acceptable ACK without text while the peer's window is zero: that is the answer to a probe (MUST-37). A
	// released socket does not restart it.
	bool ProcessAcknowledgment(const TcpSegment& segment, uint32 now) {
		uint32 acknowledgment = segment.acknowledgment;
		if (TcpSequence::Before(sndUna, acknowledgment)) {
			AcknowledgeNewData(acknowledgment, now);
		} else if (acknowledgment == sndUna && IsDuplicateAcknowledgment(segment)) {
			congestion.DuplicateAcknowledgment(acknowledgment, FlightSize(), sendMaximum);
		}

		if (TcpSequence::AtOrBefore(sndUna, acknowledgment)) {
			UpdateWindow(segment);
		}

		lastAcknowledgedWindow = segment.window;
		if (sndWnd == 0U && segment.data.empty() && !released) {
			progressMs = now;
		}

		if (finRequested && TcpSequence::Before(finSequence, sndUna)) {
			if (state == TcpState::finWait1) {
				state = TcpState::finWait2;
				finWait2StartMs = now;
			} else if (state == TcpState::closing) {
				EnterTimeWait(now);
			} else if (state == TcpState::lastAck) {
				Close();
				return false;
			}
		}

		return true;
	}


	// SND.UNA moves to acknowledgment, which is past it. The bytes of the ring that are acknowledged are dropped; a SYN or a FIN in the range
	// takes no byte of the ring. The congestion window grows by the data (RFC 5681 section 3.1, RFC 6582 section 3.2), the timer restarts
	// (RFC 6298 section 5.3, and inside a recovery only at the first partial acknowledgment, RFC 6582 section 3.2 step 3), and a timed round
	// trip is measured when its segment is acknowledged (RFC 6298 section 3).
	void AcknowledgeNewData(uint32 acknowledgment, uint32 now) {
		uint32 dataEnd = acknowledgment;
		if (finRequested && TcpSequence::Before(finSequence, acknowledgment)) {
			dataEnd = finSequence;
		}

		uint32 start = RingStart();
		synAcknowledged = true;
		uint32 bytes = TcpSequence::Before(start, dataEnd) ? dataEnd - start : 0U;
		if (bytes > 0U) {
			sendRing.Drop(static_cast<uint16>(bytes));
		}

		sndUna = acknowledgment;
		softError = ResultStatus::ok;
		if (TcpSequence::Before(sndNxt, sndUna)) {
			sndNxt = sndUna;
		}

		segmentTimedOut = false;
		probing = false;
		if (bytes > 0U) {
			congestion.NewDataAcknowledged(bytes, sndUna, FlightSize());
		}

		if (timing && TcpSequence::AtOrBefore(timedEnd, acknowledgment)) {
			timer.Sample(now - timedStartMs);
			timing = false;
		}

		bool partialAcknowledgment = congestion.RetransmitRequested();
		if (sndUna == sendMaximum) {
			retransmitArmed = false;
			recoveryTimerRestarted = false;
		} else if (!partialAcknowledgment || !recoveryTimerRestarted) {
			RestartRetransmit(now);
			recoveryTimerRestarted = partialAcknowledgment;
		}

		progressMs = now;
	}


	// A duplicate ACK by RFC 5681 section 2: data is outstanding, the ACK carries no data, neither SYN nor FIN is set, and the window is the one
	// of the last ACK. The acknowledgment number equal to SND.UNA is checked by the caller. While the probe timer runs no ACK is a duplicate:
	// the byte of a probe lies outside the peer's window, so it is not taken as outstanding data, and an answer that refuses it is no sign of
	// a loss.
	bool IsDuplicateAcknowledgment(const TcpSegment& segment) const {
		return !probing && sendMaximum != sndUna && segment.data.empty() && !segment.Has(TcpSegment::flagSyn) && !segment.Has(TcpSegment::flagFin) && segment.window == lastAcknowledgedWindow;
	}


	// The send window (RFC 9293 section 3.10.7.4, fifth step): taken from a segment that is newer than the last one that set it, by SND.WL1 and
	// SND.WL2.
	void UpdateWindow(const TcpSegment& segment) {
		bool newer = TcpSequence::Before(sndWl1, segment.sequence) || (sndWl1 == segment.sequence && TcpSequence::AtOrBefore(sndWl2, segment.acknowledgment));
		if (!newer) {
			return;
		}

		sndWnd = segment.window;
		sndWl1 = segment.sequence;
		sndWl2 = segment.acknowledgment;
		if (sndWnd > maxSndWnd) {
			maxSndWnd = sndWnd;
		}
	}


	// The text and the FIN of an acceptable segment (RFC 9293 section 3.10.7.4, seventh and eighth steps). dataSequence is the sequence number of
	// the first byte of the text. The part before RCV.NXT is cut, and the part past the window too (the segment is then acknowledged). Text that
	// starts after RCV.NXT is a gap: one duplicate ACK is owed for it (RFC 5681 section 4.2), and with the option its bytes are written ahead, unless
	// the list is full. Text that takes RCV.NXT on from a gap is published with the ranges that it reaches, and it is acknowledged at once (RFC
	// 5681 section 4.2). Otherwise the first segment with text starts the delayed ACK time, and the next segment with text makes the ACK due at once
	// (RFC 9293 section 3.8.6.3). Returns true
	// when a reset is due, which happens when text arrives after the application has released the connection (RFC 1122 section 4.2.2.13).
	bool ProcessText(const TcpSegment& segment, uint32 dataSequence, uint32 now, TcpSegment& reset) {
		if (state != TcpState::established && state != TcpState::finWait1 && state != TcpState::finWait2) {
			return false;
		}

		std::span<const uint8> text = segment.data;
		if (TcpSequence::Before(dataSequence, rcvNxt)) {
			uint32 overlap = rcvNxt - dataSequence;
			text = overlap < text.size() ? text.subspan(overlap) : std::span<const uint8>();
		}

		if (released && !text.empty()) {
			reset = ResetSegment(AcknowledgmentSequence());
			Close();
			return true;
		}

		uint32 start = TcpSequence::Later(dataSequence, rcvNxt);
		uint32 textEnd = start + static_cast<uint32>(text.size());
		bool beyondWindow = TcpSequence::Before(receiveEdge, textEnd);
		if (beyondWindow) {
			uint32 room = TcpSequence::Before(start, receiveEdge) ? receiveEdge - start : 0U;
			text = text.first(room);
		}

		if constexpr (OutOfOrderRanges > 0U) {
			if (segment.Has(TcpSegment::flagFin) && !peerFinTaken) {
				RememberFin(dataSequence + static_cast<uint32>(segment.data.size()));
			}

			// Text beyond the remembered FIN is not written: the stream ends there. Text that starts at or after the FIN is answered as text
			// beyond RCV.NXT, and a FIN that RCV.NXT has reached is taken below.
			if (writtenAhead.finSeen && !text.empty()) {
				if (!TcpSequence::Before(start, writtenAhead.finSequence)) {
					text = std::span<const uint8>();
					if (start != rcvNxt) {
						OweDuplicateAcknowledgment();
						return false;
					}

					ackPending = true;
				} else if (TcpSequence::Before(writtenAhead.finSequence, start + static_cast<uint32>(text.size()))) {
					text = text.first(static_cast<std::size_t>(writtenAhead.finSequence - start));
				}
			}
		}

		if (!text.empty()) {
			if (start != rcvNxt) {
				gapSeen = true;
				OweDuplicateAcknowledgment();
				if constexpr (OutOfOrderRanges > 0U) {
					WriteAheadText(start, text);
				}

				return false;
			}

			uint16 pushed = receiveRing.Push(text);
			rcvNxt += static_cast<uint32>(pushed);
			if constexpr (OutOfOrderRanges > 0U) {
				PublishWrittenAhead();
			}

			duplicateAcknowledgmentsOwed = 0U;
			if (gapSeen) {
				gapSeen = false;
				ackPending = true;
			}

			// The bytes of this segment may have filled a part of a gap and left another one open: the ACK of the next segment at RCV.NXT
			// is then owed at once too (RFC 5681 section 4.2).
			if constexpr (OutOfOrderRanges > 0U) {
				gapSeen = GapRemains();
			}

			if (delayedAckArmed) {
				ackPending = true;
			} else {
				delayedAckArmed = true;
				delayedAckDueMs = now + delayedAckMs;
			}
		}

		if constexpr (OutOfOrderRanges > 0U) {
			if (writtenAhead.finSeen && !peerFinTaken && rcvNxt == writtenAhead.finSequence) {
				TakeFin(now);
			}
		}

		if (beyondWindow) {
			ackPending = true;
			return false;
		}

		if constexpr (OutOfOrderRanges > 0U) {
			if (segment.Has(TcpSegment::flagFin) && !peerFinTaken) {
				uint32 finPosition = dataSequence + static_cast<uint32>(segment.data.size());

				// A FIN that is not taken here owes an ACK when it lies outside the window or at or behind RCV.NXT (a wrong peer's FIN). When it lies
				// beyond RCV.NXT it owes a duplicate ACK (RFC 5681 section 4.2).
				if (!TcpSequence::Before(finPosition, receiveEdge) || !TcpSequence::Before(rcvNxt, finPosition)) {
					ackPending = true;
				} else {
					// The bytes before a FIN beyond RCV.NXT are missing, so the FIN opens a gap. The RFC's "gap in the sequence space" (RFC 5681
					// section 4.2) takes the FIN's sequence number as well, so the ACK of a segment that fills part of it goes out at once.
					gapSeen = true;
					OweDuplicateAcknowledgment();
				}
			}
		} else if (segment.Has(TcpSegment::flagFin) && !peerFinTaken) {
			uint32 finPosition = dataSequence + static_cast<uint32>(segment.data.size());
			if (!TcpSequence::Before(finPosition, receiveEdge)) {
				// A FIN at or past the right edge is outside the window (RFC 9293 section 3.10.7.4, first step): it is not taken, and an ACK is owed.
				ackPending = true;
			} else if (rcvNxt == finPosition) {
				TakeFin(now);
			} else if (TcpSequence::Before(rcvNxt, finPosition)) {
				if (duplicateAcknowledgmentsOwed < duplicateAcknowledgmentsCap) {
					duplicateAcknowledgmentsOwed++;
				}
			}
		}

		return false;
	}


	// One duplicate ACK is owed for a segment beyond RCV.NXT, counted up to duplicateAcknowledgmentsCap (RFC 5681 section 4.2).
	void OweDuplicateAcknowledgment() {
		if (duplicateAcknowledgmentsOwed < duplicateAcknowledgmentsCap) {
			duplicateAcknowledgmentsOwed++;
		}
	}


	// Remembers the FIN of a segment, with its number, when the FIN lies inside the window and at or beyond RCV.NXT. The first FIN that comes is
	// the end of the peer's stream: a FIN with another number later is a wrong peer, and it is not remembered. The ranges that lie beyond the FIN
	// are cut off, since no byte lies past the end of the stream (RFC 9293 section 3.10.7.4, eighth step).
	void RememberFin(uint32 finPosition) {
		if (writtenAhead.finSeen || TcpSequence::Before(finPosition, rcvNxt) || !TcpSequence::Before(finPosition, receiveEdge)) {
			return;
		}

		writtenAhead.finSeen = true;
		writtenAhead.finSequence = finPosition;
		std::size_t kept = 0U;
		for (std::size_t index = 0U; index < writtenAhead.count; index++) {
			typename WrittenAhead<OutOfOrderRanges>::Range range = writtenAhead.ranges[index];
			if (TcpSequence::AtOrBefore(finPosition, range.start)) {
				continue;
			}

			if (TcpSequence::Before(finPosition, range.end)) {
				range.end = finPosition;
			}

			writtenAhead.ranges[kept] = range;
			kept++;
		}

		writtenAhead.count = kept;
	}


	// Writes the text of a segment that starts beyond RCV.NXT into the receive ring, at its place behind the held bytes, and records its range. The
	// text lies inside the window, so its places fit in the ring. The window's right edge is set to RCV.NXT plus the free space when it moves, which
	// is readPosition + capacity, where readPosition is the first unread byte; a read raises readPosition and never lowers it, so the edge never lies
	// past readPosition + capacity. A place of the text is below the edge, so it is below the free space counted from the held end, and WriteAhead
	// takes it. A range that touches no other range needs a place in the list: with the list full, the text is dropped, and its sender sends it again.
	void WriteAheadText(uint32 start, std::span<const uint8> text) {
		uint32 end = start + static_cast<uint32>(text.size());
		std::size_t first = 0U;
		while (first < writtenAhead.count && TcpSequence::Before(writtenAhead.ranges[first].end, start)) {
			first++;
		}

		std::size_t last = first;
		while (last < writtenAhead.count && TcpSequence::AtOrBefore(writtenAhead.ranges[last].start, end)) {
			last++;
		}

		if (first == last) {
			if (writtenAhead.count == OutOfOrderRanges) {
				return;
			}

			for (std::size_t index = writtenAhead.count; index > first; index--) {
				writtenAhead.ranges[index] = writtenAhead.ranges[index - 1U];
			}

			writtenAhead.ranges[first] = typename WrittenAhead<OutOfOrderRanges>::Range{ start, end };
			writtenAhead.count++;
		} else {
			uint32 mergedStart = TcpSequence::Before(start, writtenAhead.ranges[first].start) ? start : writtenAhead.ranges[first].start;
			writtenAhead.ranges[first].start = mergedStart;
			writtenAhead.ranges[first].end = TcpSequence::Later(end, writtenAhead.ranges[last - 1U].end);
			std::size_t removed = last - first - 1U;
			for (std::size_t index = first + 1U; index + removed < writtenAhead.count; index++) {
				writtenAhead.ranges[index] = writtenAhead.ranges[index + removed];
			}

			writtenAhead.count -= removed;
		}

		receiveRing.WriteAhead(static_cast<uint16>(start - rcvNxt), text);
	}


	// Publishes the ranges that RCV.NXT has reached: a range that starts at or before RCV.NXT is published up to its end and then removed. The
	// caller has just pushed the in-order bytes, so the held end is RCV.NXT and the places of the ranges follow it.
	void PublishWrittenAhead() {
		while (writtenAhead.count > 0U && TcpSequence::AtOrBefore(writtenAhead.ranges[0].start, rcvNxt)) {
			uint32 end = writtenAhead.ranges[0].end;
			if (TcpSequence::Before(rcvNxt, end)) {
				uint16 counted = receiveRing.PublishAhead(static_cast<uint16>(end - rcvNxt));
				rcvNxt += static_cast<uint32>(counted);
			}

			for (std::size_t index = 1U; index < writtenAhead.count; index++) {
				writtenAhead.ranges[index - 1U] = writtenAhead.ranges[index];
			}

			writtenAhead.count--;
		}
	}


	// Whether a gap lies ahead of RCV.NXT after the bytes were published: a range that is kept, or a remembered FIN beyond RCV.NXT, since the bytes
	// before the FIN are missing. Only the connection with the option has such gaps.
	bool GapRemains() const {
		return writtenAhead.count > 0U || (writtenAhead.finSeen && !peerFinTaken && TcpSequence::Before(rcvNxt, writtenAhead.finSequence));
	}


	// Forgets the ranges and the remembered FIN. The bytes stay in the ring, where no range names them, and the ring takes them back as it
	// writes. Called where the connection ends or is opened again.
	void ForgetWrittenAhead() {
		if constexpr (OutOfOrderRanges > 0U) {
			writtenAhead.count = 0U;
			writtenAhead.finSeen = false;
		}
	}


	// The peer's FIN is taken: RCV.NXT moves over it, an ACK is owed at once, and the state moves on (RFC 9293 section 3.10.7.4, eighth step).
	void TakeFin(uint32 now) {
		peerFinTaken = true;
		rcvNxt += 1U;
		duplicateAcknowledgmentsOwed = 0U;
		gapSeen = false;
		ackPending = true;
		if (state == TcpState::established) {
			state = TcpState::closeWait;
		} else if (state == TcpState::finWait1) {
			state = TcpState::closing;
		} else if (state == TcpState::finWait2) {
			EnterTimeWait(now);
		}
	}


	// The sequence check of RFC 9293 section 3.10.7.4, first step, with the four cases of its table 6. RCV.WND is the edge less RCV.NXT. With
	// RCV.WND zero, the special allowance of the same section takes a segment at RCV.NXT, so that its ACK is processed; its text and FIN are
	// then dropped by ProcessText, and an ACK is owed.
	bool Acceptable(const TcpSegment& segment) const {
		uint32 window = Advertised();
		if (window == 0U) {
			return segment.sequence == rcvNxt;
		}

		uint32 length = segment.SequenceLength();
		uint32 windowEnd = rcvNxt + window;
		if (length == 0U) {
			return TcpSequence::AtOrBefore(rcvNxt, segment.sequence) && TcpSequence::Before(segment.sequence, windowEnd);
		}

		uint32 lastByte = segment.sequence + length - 1U;
		bool startsInside = TcpSequence::AtOrBefore(rcvNxt, segment.sequence) && TcpSequence::Before(segment.sequence, windowEnd);
		bool endsInside = TcpSequence::AtOrBefore(rcvNxt, lastByte) && TcpSequence::Before(lastByte, windowEnd);
		return startsInside || endsInside;
	}


	// An ACK that RFC 5961 section 5 accepts: the number lies in (SND.UNA - MAX.SND.WND, sendMaximum].
	bool AckInRange(uint32 acknowledgment) const {
		return TcpSequence::AtOrBefore(sndUna - maxSndWnd, acknowledgment) && TcpSequence::AtOrBefore(acknowledgment, sendMaximum);
	}


	// The ACK of our SYN (RFC 9293 section 3.10.7.3, first step): SND.UNA < SEG.ACK <= sendMaximum.
	bool AcknowledgesSyn(uint32 acknowledgment) const {
		return TcpSequence::Before(sndUna, acknowledgment) && TcpSequence::AtOrBefore(acknowledgment, sendMaximum);
	}


	// The ACK of a segment that the connection does not accept: it is owed for a segment with text at once, and for a segment without text
	// only when the challenge limit allows it (RFC 5961 section 7).
	void ReplyAcknowledgment(const TcpSegment& segment, uint32 now) {
		if (segment.data.empty() && !AllowChallengeAck(now)) {
			return;
		}

		ackPending = true;
	}


	// One more challenge ACK in the current interval of challengeIntervalMs, or false when the interval already has challengeLimit of them.
	bool AllowChallengeAck(uint32 now) {
		if (Ticks::Elapsed(now, challengeWindowStartMs, challengeIntervalMs)) {
			challengeWindowStartMs = now;
			challengesInWindow = 0U;
		}

		if (challengesInWindow >= challengeLimit) {
			return false;
		}

		challengesInWindow++;
		return true;
	}


	// The retransmission of the head segment, when the congestion control asks for it (RFC 5681 section 3.2 step 2, RFC 6582 section 3.2). One
	// segment at SND.UNA, at most the send segment size and the peer's window, and no further than sendMaximum. SND.NXT does not move for it.
	bool NextRetransmission(TcpOutgoing& outgoing) const {
		if (!congestion.RetransmitRequested()) {
			return false;
		}

		uint32 dataEnd = RingEnd();
		if (TcpSequence::Before(sendMaximum, dataEnd)) {
			dataEnd = sendMaximum;
		}

		if (!TcpSequence::Before(sndUna, dataEnd)) {
			return false;
		}

		uint32 length = dataEnd - sndUna;
		if (length > sendSegmentBytes) {
			length = sendSegmentBytes;
		}

		if (length > sndWnd) {
			length = sndWnd;
		}

		if (length == 0U) {
			return false;
		}

		uint32 headEnd = sndUna + length;
		uint8 flags = TcpSegment::flagAcknowledge;
		if (finRequested && headEnd == finSequence) {
			flags = static_cast<uint8>(flags | TcpSegment::flagFin);
		}

		outgoing.header = Header(flags, sndUna);
		outgoing.dataOffset = sndUna - RingStart();
		outgoing.dataLength = static_cast<uint16>(length);
		outgoing.retransmission = true;
		return true;
	}


	// The text from SND.NXT that may be sent now (RFC 9293 section 3.8.6.2.1, Fs = 1/2). The usable window U is the smaller of SND.WND and the
	// congestion window, less the flight. Text below sendMaximum is a retransmission, and the Nagle and silly window rules never hold it: when
	// the rules hold the new text of the segment, the bytes below sendMaximum still go out, alone, up to sendMaximum. New text goes when a full
	// segment fits (rule 1), or, when the Nagle bracket allows it (nothing outstanding, or noDelay), when all queued text fits (rule 2, every
	// byte counts as pushed) or when at least half of Max(SND.WND) fits (rule 3). When the override of rule 4 is due (the probe timer expired
	// with a window that is not zero), the text goes out under none of these rules. The FIN rides on the last text when it lies inside the
	// window, and PSH is set on the segment that empties the ring.
	bool NextText(TcpOutgoing& outgoing) const {
		uint32 dataEnd = RingEnd();
		if (!TcpSequence::Before(sndNxt, dataEnd)) {
			return false;
		}

		uint32 window = congestion.Window() < sndWnd ? congestion.Window() : sndWnd;
		uint32 flight = FlightSize();
		uint32 usable = window > flight ? window - flight : 0U;
		if (usable == 0U) {
			return false;
		}

		uint32 waiting = dataEnd - sndNxt;
		uint32 sendable = waiting < usable ? waiting : usable;
		bool retransmission = TcpSequence::Before(sndNxt, sendMaximum);
		uint32 length = sendable < sendSegmentBytes ? sendable : sendSegmentBytes;
		bool allowed = overrideDue;
		if (!allowed) {
			bool full = sendable >= sendSegmentBytes;
			bool nagleOpen = settings.noDelay || flight == 0U;
			bool allQueued = waiting <= usable;
			bool halfWindow = 2U * sendable >= maxSndWnd;
			allowed = full || (nagleOpen && (allQueued || halfWindow));
		}

		if (!allowed) {
			if (!retransmission) {
				return false;
			}

			// The rules hold the new bytes, but the bytes below sendMaximum are a retransmission: they go out alone, up to sendMaximum.
			uint32 resent = sendMaximum - sndNxt;
			if (length > resent) {
				length = resent;
			}
		}

		uint32 segmentEnd = sndNxt + length;
		uint8 flags = TcpSegment::flagAcknowledge;
		if (segmentEnd == dataEnd) {
			flags = static_cast<uint8>(flags | TcpSegment::flagPush);
		}

		if (finRequested && segmentEnd == finSequence && TcpSequence::Before(finSequence, sndUna + window)) {
			flags = static_cast<uint8>(flags | TcpSegment::flagFin);
		}

		outgoing.header = Header(flags, sndNxt);
		outgoing.dataOffset = sndNxt - RingStart();
		outgoing.dataLength = static_cast<uint16>(length);
		outgoing.retransmission = retransmission;
		return true;
	}


	// The FIN alone, when all the text before it has been sent (RFC 9293 section 3.10.4, the FIN goes after the queued SENDs). The window holds it
	// as it holds text: it goes when its place lies before SND.UNA + min(SND.WND, cwnd), or when its place is SND.UNA, since then nothing lies
	// before it (RFC 9293 section 3.8.6.2.1).
	bool NextFin(TcpOutgoing& outgoing) const {
		if (!finRequested || sndNxt != finSequence) {
			return false;
		}

		uint32 window = congestion.Window() < sndWnd ? congestion.Window() : sndWnd;
		if (finSequence != sndUna && !TcpSequence::Before(finSequence, sndUna + window)) {
			return false;
		}

		outgoing.header = Header(static_cast<uint8>(TcpSegment::flagFin | TcpSegment::flagAcknowledge), finSequence);
		outgoing.retransmission = TcpSequence::Before(sndNxt, sendMaximum);
		return true;
	}


	// The zero-window probe (RFC 9293 section 3.8.6.1): one byte at SND.UNA, when the probe timer has expired and the byte is still in the ring.
	// It moves sendMaximum but not SND.NXT, since the peer has not taken the byte yet. It is never timed (RFC 6298 section 3).
	bool NextProbe(TcpOutgoing& outgoing) const {
		if (!probeNeeded || !TextAt(sndUna)) {
			return false;
		}

		outgoing.header = Header(TcpSegment::flagAcknowledge, sndUna);
		outgoing.dataOffset = sndUna - RingStart();
		outgoing.dataLength = 1U;
		outgoing.retransmission = true;
		outgoing.probe = true;
		return true;
	}


	// The ACK that is owed now: an ACK for a segment that needs it at once, a duplicate ACK for each gap segment, or the delayed ACK that is due.
	bool AcknowledgmentOwed(uint32 now) const {
		return ackPending || duplicateAcknowledgmentsOwed > 0U || (delayedAckArmed && Ticks::Reached(now, delayedAckDueMs));
	}


	// The sequence number of an ACK without data: sendMaximum, or SND.NXT while the probe timer runs, since the peer has not taken the probe's byte.
	uint32 AcknowledgmentSequence() const {
		return probing ? sndNxt : sendMaximum;
	}


	// The expiry of the timer (RFC 6298 section 5.5, 5.7; RFC 5681 section 3.1 for the window). While probing is set, the expiry is the probe timer
	// (ProbeExpired), which is not a loss and leaves the retransmission time-out alone. A handshake time-out backs off and resends the SYN or the
	// SYN,ACK. A time-out of data with a window of zero is not a loss either: nothing is outstanding then, so SND.NXT goes back to SND.UNA, and the
	// probes start (RFC 9293 section 3.8.6.1). Any other time-out of data is a loss: it backs off, and SND.NXT goes back to SND.UNA, so the data is
	// sent again. The round-trip timing of the segments is dropped, since a retransmitted one is not measured (RFC 6298 section 3).
	void TimeOut(uint32 now, bool handshake) {
		timing = false;
		if (handshake) {
			timer.BackOff();
			synRetransmitted = true;
			sndNxt = sndUna;
			retransmitDueMs = now + timer.TimeoutMs();
			return;
		}

		if (probing) {
			ProbeExpired(now);
			return;
		}

		if (sndWnd == 0U && TextAt(sndUna)) {
			sndNxt = sndUna;
			probing = true;
			probeIntervalMs = timer.TimeoutMs();
			retransmitDueMs = now + probeIntervalMs;
			return;
		}

		uint32 flight = FlightSize();
		timer.BackOff();
		congestion.Timeout(flight, sendMaximum, !segmentTimedOut);
		segmentTimedOut = true;
		probing = false;
		sndNxt = sndUna;
		retransmitDueMs = now + timer.TimeoutMs();
	}


	// The expiry of the probe timer (RFC 9293 section 3.8.6.1 and rule 4 of section 3.8.6.2.1). With a window of zero, one byte at SND.UNA is due,
	// when the byte is still in the ring. With a window that is not zero, the silly window rule holds the text, and the override sends it as
	// ordinary text of the window and the segment size. Either way the next expiry comes after twice the interval, up to the largest time-out
	// (SHLD-30). The retransmission timer is not touched.
	void ProbeExpired(uint32 now) {
		if (sndWnd == 0U) {
			probeNeeded = TextAt(sndUna);
		} else {
			overrideDue = true;
		}

		probeIntervalMs *= 2U;
		if (probeIntervalMs > TcpRetransmitTimer::maximumMs) {
			probeIntervalMs = TcpRetransmitTimer::maximumMs;
		}

		retransmitDueMs = now + probeIntervalMs;
	}


	// The probe timer starts when text waits, nothing is outstanding, and the rules of the sender let nothing go (RFC 9293 section 3.8.6.2.1,
	// rule 4 is the override that the probe timer gives). Its first interval is the present time-out. The give-up time starts here, since the
	// text now waits for the peer.
	void ArmProbe(uint32 now) {
		if (retransmitArmed || !SendingAllowed() || !TcpSequence::Before(sndNxt, RingEnd()) || FlightSize() != 0U) {
			return;
		}

		TcpOutgoing scratch;
		if (NextText(scratch)) {
			return;
		}

		retransmitArmed = true;
		probing = true;
		progressMs = now;
		probeIntervalMs = timer.TimeoutMs();
		retransmitDueMs = now + probeIntervalMs;
	}


	// The time until RunKeepAlive acts, as TcpConnection::MillisecondsToDeadline counts it. It mirrors RunKeepAlive: a state in which the keep-alive
	// does not apply has no deadline.
	uint32 KeepAliveDeadline(uint32 now) const {
		if (settings.keepAliveMs == 0U || !KeepAliveApplies()) {
			return Ticks::NoDeadline;
		}

		if (!keepAliveOutstanding) {
			if (FlightSize() != 0U || sendMaximum != sndUna) {
				return Ticks::NoDeadline;
			}

			return Ticks::UntilElapsed(now, lastArrivalMs, settings.keepAliveMs);
		}

		uint32 next = Ticks::UntilElapsed(now, keepAliveFirstMs, limits.giveUpMs);
		if (!keepAliveNeeded) {
			next = Ticks::Sooner(next, Ticks::UntilElapsed(now, keepAliveSentMs, keepAliveIntervalMs));
		}

		return next;
	}


	// The keep-alive (RFC 1122 section 4.2.3.6): after keepAliveMs with no segment received, and with nothing outstanding, one is due; then one
	// every keepAliveIntervalMs until the peer answers. The connection is given up giveUpMs after the first unanswered one.
	void RunKeepAlive(uint32 now) {
		if (settings.keepAliveMs == 0U || !KeepAliveApplies()) {
			keepAliveOutstanding = false;
			keepAliveNeeded = false;
			return;
		}

		if (!keepAliveOutstanding) {
			if (FlightSize() == 0U && sendMaximum == sndUna && Ticks::Elapsed(now, lastArrivalMs, settings.keepAliveMs)) {
				keepAliveOutstanding = true;
				keepAliveNeeded = true;
				keepAliveFirstMs = now;
			}

			return;
		}

		if (Ticks::Elapsed(now, keepAliveFirstMs, limits.giveUpMs)) {
			GiveUp();
			return;
		}

		if (!keepAliveNeeded && Ticks::Elapsed(now, keepAliveSentMs, keepAliveIntervalMs)) {
			keepAliveNeeded = true;
		}
	}


	// The congestion window restarts after an idle time, which is one time-out without text sent, while nothing is outstanding and text waits
	// (RFC 5681 section 4.1).
	void RunIdle(uint32 now) {
		if (SendingAllowed() && FlightSize() == 0U && TcpSequence::Before(sndNxt, RingEnd()) && Ticks::Elapsed(now, lastTextSentMs, timer.TimeoutMs())) {
			congestion.Idle();
		}
	}


	// The state of the close. The FIN is queued when the connection has a send side: the state moves on at once, and the FIN goes out after the
	// queued data. In SYN-RECEIVED the state waits for the handshake (RFC 9293 section 3.10.4): the FIN is queued and the state moves when the
	// connection is established.
	void QueueFin() {
		if (state == TcpState::synReceived) {
			BeginFin();
		} else if (state == TcpState::established) {
			BeginFin();
			state = TcpState::finWait1;
		} else if (state == TcpState::closeWait) {
			BeginFin();
			state = TcpState::lastAck;
		}
	}


	// Marks the FIN as queued. Its place in the sequence is the end of the ring, which does not grow after this call.
	void BeginFin() {
		if (!finRequested) {
			finRequested = true;
			finSequence = RingEnd();
		}
	}


	void EnterTimeWait(uint32 now) {
		state = TcpState::timeWait;
		timeWaitStartMs = now;
		retransmitArmed = false;
		resetPending = false;
		timing = false;
	}


	// The connection is closed without an error: nothing is sent and no timer runs.
	void Close() {
		state = TcpState::closed;
		retransmitArmed = false;
		probing = false;
		probeNeeded = false;
		overrideDue = false;
		resetPending = false;
		keepAliveNeeded = false;
		keepAliveOutstanding = false;
		ackPending = false;
		delayedAckArmed = false;
		timing = false;
		ForgetWrittenAhead();
	}


	// The connection is closed with an error, and the send ring is dropped. The receive ring keeps its bytes for the application.
	void Abandon(ResultStatus failure) {
		Close();
		error = failure;
		sendRing.Clear();
	}


	// The give-up time has passed without progress. A released socket has nobody to answer for it, so it is aborted and a RST is sent (RFC
	// 9293 section 3.8.6.1: MUST-37 is subject to the implementation's resource management concerns).
	void GiveUp() {
		bool sendsReset = released;
		uint32 sequence = AcknowledgmentSequence();
		Abandon(TimeoutFailure());
		if (sendsReset) {
			resetSequence = sequence;
			resetPending = true;
		}
	}


	// connectionTimedOut, or the soft error that was stored (RFC 1122 section 4.2.3.9, which the soft error replaces the timeout with).
	ResultStatus TimeoutFailure() const {
		return softError != ResultStatus::ok ? softError : ResultStatus::connectionTimedOut;
	}


	// The state in which a segment may carry data: the connection has passed the handshake and has a send side.
	bool SendingAllowed() const {
		return state == TcpState::established || state == TcpState::closeWait || state == TcpState::finWait1 || state == TcpState::closing || state == TcpState::lastAck;
	}


	// The states in which keep-alives run: the synchronized states that are not in TIME-WAIT.
	bool KeepAliveApplies() const {
		return SendingAllowed() || state == TcpState::finWait2;
	}


	// The first byte of the send ring: SND.UNA, or one past the ISS while the SYN is not yet acknowledged (the SYN has no place in the ring).
	uint32 RingStart() const {
		return synAcknowledged ? sndUna : sndUna + 1U;
	}


	// One past the last byte of the send ring: the place of the FIN once it is queued.
	uint32 RingEnd() const {
		return RingStart() + static_cast<uint32>(sendRing.Size());
	}


	// True when the byte at sequence number sequence is in the send ring.
	bool TextAt(uint32 sequence) const {
		return TcpSequence::AtOrBefore(RingStart(), sequence) && TcpSequence::Before(sequence, RingEnd());
	}


	uint32 FlightSize() const {
		return sndNxt - sndUna;
	}


	// The window that the connection can advertise now, from the free space of the receive ring, capped by the field of the header.
	uint32 OfferedWindow() const {
		uint32 freeSpace = receiveRing.GetFreeSpace();
		return freeSpace < windowMaximum ? freeSpace : windowMaximum;
	}


	// RCV.WND: the edge less RCV.NXT. The edge is never behind RCV.NXT.
	uint32 Advertised() const {
		return receiveEdge - rcvNxt;
	}


	// The window field of an outgoing segment. The SYN carries the free space of the ring, since no edge exists before the peer's SYN.
	uint16 WindowField() const {
		uint32 window = state == TcpState::synSent ? OfferedWindow() : Advertised();
		return static_cast<uint16>(window < windowMaximum ? window : windowMaximum);
	}


	// The window update of RFC 9293 section 3.8.6.2.2 with Fr = 1/2. The right edge stays where it is while the reduction is small: it moves to
	// RCV.NXT plus the free space only when that place lies past the edge by at least the smaller of half the receive buffer and our segment
	// size, and then an ACK is owed. The growth is measured from the edge, over any number of reads. No update is owed after the peer's FIN.
	void OfferWindowUpdate() {
		if (peerFinTaken) {
			return;
		}

		uint32 candidate = rcvNxt + OfferedWindow();
		if (!TcpSequence::Before(receiveEdge, candidate)) {
			return;
		}

		uint32 capacity = static_cast<uint32>(receiveRing.GetFreeSpace()) + receiveRing.Size();
		uint32 threshold = capacity / 2U;
		if (ownSegmentSize < threshold) {
			threshold = ownSegmentSize;
		}

		if (candidate - receiveEdge >= threshold) {
			receiveEdge = candidate;
			ackPending = true;
		}
	}


	// The MSS option of the peer sets the send segment size, and the congestion control starts from it (RFC 9293 section 3.7.1; RFC 5681
	// section 3.1 for the initial window). Without the option the size is 536. Our own limit is the upper bound of the size, whatever the peer offers.
	void UsePeerSegmentSize(uint16 maximumSegmentSize) {
		uint16 size = defaultSegmentBytes;
		if (maximumSegmentSize != 0U) {
			size = maximumSegmentSize < minimumSegmentBytes ? minimumSegmentBytes : maximumSegmentSize;
		}

		if (size > limits.maximumSendSegmentBytes) {
			size = limits.maximumSendSegmentBytes;
		}

		sendSegmentBytes = size;
		congestion.Reset(size, iss, synRetransmitted);
	}


	void RestartRetransmit(uint32 now) {
		retransmitArmed = true;
		retransmitDueMs = now + timer.TimeoutMs();
	}


	// A header with the given flags and sequence number, the ports and the window. The ACK number is RCV.NXT when the ACK flag is set.
	TcpSegment Header(uint8 flags, uint32 sequence) const {
		TcpSegment header;
		header.sourcePort = ownEndpoint.port;
		header.destinationPort = peerEndpoint.port;
		header.sequence = sequence;
		header.flags = flags;
		if ((flags & TcpSegment::flagAcknowledge) != 0U) {
			header.acknowledgment = rcvNxt;
		}

		header.window = WindowField();
		return header;
	}


	// The RST that the connection sends in its own name, with no ACK (RFC 9293 section 3.5.2 and 3.10.5). The caller gives the sequence number,
	// which is AcknowledgmentSequence() read while the connection still stands: after a time-out SND.NXT is back at SND.UNA, and a RST there
	// would lie before the peer's RCV.NXT, which the peer discards (RFC 5961 section 3.2).
	TcpSegment ResetSegment(uint32 sequence) const {
		TcpSegment reset;
		reset.sourcePort = ownEndpoint.port;
		reset.destinationPort = peerEndpoint.port;
		reset.sequence = sequence;
		reset.flags = TcpSegment::flagReset;
		return reset;
	}
};


// The connection of a builder without TcpOutOfOrder.
using TcpConnection = BasicTcpConnection<0U>;


}
