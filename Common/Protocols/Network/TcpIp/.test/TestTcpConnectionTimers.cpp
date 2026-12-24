#include "TcpConnectionTestSupport.h"
#include <VhalCheck.h>
#include <Protocols/Network/TcpIp/TcpConnection.h>
#include <Protocols/Network/TcpIp/TcpSegment.h>
#include <Protocols/Network/TcpIp/TcpSocket.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <string>
#include <vector>


// The timers of a connection: TIME-WAIT, the FIN-WAIT-2 limit of a released socket, the give-up time, the zero-window probe, the keep-alive,
// the idle restart of the window, the round trip of RFC 6298, and LowerSegmentSize (RFC 1191 section 6.4). Our ISS is 1000 and the peer's is
// 5000 unless a test says otherwise; the peer's window is 8192 and the segment size is 536. The time-out of a retransmission starts at 1000 ms
// and doubles (RFC 6298 section 2.1, 5.5), up to 60000 ms, and the tests use a give-up time of 100000 ms.
using TcpIp::TcpConnection;
using TcpIp::TcpSegment;
using TcpIp::TcpState;


namespace {


constexpr uint8 flagsFinAck = static_cast<uint8>(TcpSegment::flagFin | TcpSegment::flagAcknowledge);
constexpr uint8 flagsSynAck = static_cast<uint8>(TcpSegment::flagSyn | TcpSegment::flagAcknowledge);


// Opens a connection with ISS 1000, takes the SYN, and delivers the SYN,ACK with the peer's ISS 5000, a window of 8192 and no MSS option.
// The timers of these tests use the defaults of the connection (RFC 6298 section 2.4 floor of 1 s), not the faster limits of the other tests.
void Establish(TcpConnectionTest::Harness& harness, TcpConnectionTest::Peer& peer, const TcpIp::TcpSocketSettings& settings = TcpIp::TcpSocketSettings()) {
	harness.limits = TcpIp::TcpConnection::TcpLimits();
	harness.Open(1000U, settings);
	harness.Take();
	TcpSegment reset;
	harness.Deliver(peer.Segment(flagsSynAck, 5000U, 1001U, "", 8192U), reset);
	harness.Take();
}


// RFC 9293 section 3.10.7.4, first step, and the TIME-WAIT state of its eighth step. A segment that is not acceptable is answered and starts no
// timer. The connection enters TIME-WAIT at 0 and its 2 MSL time is 60 s. At 20 s a FIN with sequence 9000 arrives: RCV.NXT is 5002 and the
// window is 2048 bytes, so 9000 is outside it and the segment is not acceptable. It starts nothing, and the connection is closed at 60 s, not
// at 80 s.
void UnacceptableFinDoesNotRestartTimeWait() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	VHAL_CHECK(harness.connection.ShutdownSend() == ResultStatus::ok);
	harness.Take();
	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsFinAck, 5001U, 1002U), reset));
	VHAL_CHECK(harness.connection.State() == TcpState::timeWait);
	harness.Take();

	harness.now = 20000U;
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsFinAck, 9000U, 1002U), reset));
	harness.Take();

	harness.now = 59999U;
	harness.connection.RunTimers(harness.now);
	VHAL_CHECK(harness.connection.State() == TcpState::timeWait);
	harness.now = 60000U;
	harness.connection.RunTimers(harness.now);
	VHAL_CHECK(harness.connection.State() == TcpState::closed);
}


// RFC 6298 section 5.5 and the give-up time of this implementation: a connection that was idle for an hour and then sends a segment does not
// give up at its next segment. The give-up time starts when the segment is sent, at 3600000 ms, so the connection is still open at 99999 ms
// after it and closed at 100000 ms, with connectionTimedOut.
void IdleConnectionDoesNotGiveUpAtItsNextSegment() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	harness.now = 3600000U;
	VHAL_CHECK(harness.Write("hello").IsOk());
	VHAL_CHECK_EQ(harness.Take().size(), 1U);

	harness.now = 3699999U;
	harness.connection.RunTimers(harness.now);
	VHAL_CHECK(harness.connection.State() == TcpState::established);
	harness.now = 3700000U;
	harness.connection.RunTimers(harness.now);
	VHAL_CHECK(harness.connection.State() == TcpState::closed);
	VHAL_CHECK(harness.connection.Status().error == ResultStatus::connectionTimedOut);
}


// MUST-37 and RFC 9293 section 3.8.6.1: a peer that answers every probe with an acceptable ACK and a window of zero keeps the connection open,
// for as long as it answers. The text of 100 bytes waits behind the zero window. The probes go out at 1, 3, 7, 15, 31, 63, 123, 183 and 243 s
// (the time-out doubles from 1 s up to 60 s), and each one is answered at once. At 250 s the connection is open, and nine probes were sent.
void PeerAnsweringProbesIsKept() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 1001U, "", 0U), reset));
	VHAL_CHECK(harness.Write(std::string(100U, 'p')).IsOk());

	uint32 probes = 0U;
	for (uint32 now = 0U; now <= 250000U; now += 1000U) {
		harness.now = now;
		std::vector<TcpConnectionTest::Taken> out = harness.Take();
		for (const TcpConnectionTest::Taken& item : out) {
			VHAL_CHECK_EQ(item.data.size(), 1U);
			VHAL_CHECK_EQ(item.header.sequence, 1001U);
			probes++;
			VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 1001U, "", 0U), reset));
		}
	}

	VHAL_CHECK_EQ(probes, 9U);
	VHAL_CHECK(harness.connection.State() == TcpState::established);
}


// RFC 9293 section 3.8.6.1 with the give-up rule of this implementation: a peer that only sends its own data does not restart the give-up
// time, so our data, which the peer never acknowledges, is given up 100 s after it was sent. The peer sends 10 bytes every 10 s with ACK 1001
// and the window of 8192; none of them acknowledges anything, so the connection ends at 100000 ms with connectionTimedOut.
void PeerSendingOnlyItsOwnDataDoesNotKeepOurDataAlive() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	VHAL_CHECK(harness.Write(std::string(536U, 'a')).IsOk());
	VHAL_CHECK_EQ(harness.Take().size(), 1U);

	TcpSegment reset;
	for (uint32 step = 1U; step <= 9U; step++) {
		harness.now = 10000U * step;
		VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U + 10U * (step - 1U), 1001U, std::string(10U, 'p'), 8192U), reset));
		harness.Take();
	}

	harness.now = 99999U;
	harness.connection.RunTimers(harness.now);
	VHAL_CHECK(harness.connection.State() == TcpState::established);
	harness.now = 100000U;
	harness.connection.RunTimers(harness.now);
	VHAL_CHECK(harness.connection.State() == TcpState::closed);
	VHAL_CHECK(harness.connection.Status().error == ResultStatus::connectionTimedOut);
}


// RFC 9293 section 3.10.4 and the give-up rule of a released socket: the application let the handle go with 100 bytes waiting behind the peer's
// zero window, so the FIN is queued behind them. The peer's answers have a window of zero and never move SND.UNA. A released socket does not
// restart the give-up time at an ACK, so the connection is aborted at 100 s after the release, and a RST is sent. The two variants are the peer
// that answers every second, and the peer that answers only the probes.
void ReleasedZeroWindowEnds(bool answerEverySecond) {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 1001U, "", 0U), reset));
	VHAL_CHECK(harness.Write(std::string(100U, 'r')).IsOk());
	harness.connection.Release(harness.now);
	VHAL_CHECK(harness.connection.State() == TcpState::finWait1);
	harness.Take();

	for (uint32 now = 1000U; now < 100000U; now += 1000U) {
		harness.now = now;
		std::vector<TcpConnectionTest::Taken> out = harness.Take();
		bool probed = !out.empty();
		if (answerEverySecond || probed) {
			VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 1001U, "", 0U), reset));
		}
	}

	harness.now = 99999U;
	harness.connection.RunTimers(harness.now);
	VHAL_CHECK(harness.connection.State() == TcpState::finWait1);

	harness.now = 100000U;
	std::vector<TcpConnectionTest::Taken> last = harness.Take();
	VHAL_CHECK(harness.connection.State() == TcpState::closed);
	VHAL_CHECK(harness.connection.Status().error == ResultStatus::connectionTimedOut);
	VHAL_CHECK_EQ(last.size(), 1U);
	if (last.size() == 1U) {
		VHAL_CHECK_EQ(last[0].header.flags, TcpSegment::flagReset);
	}
}


// RFC 9293 section 3.8.6.1 and our rule for a released socket: the peer answers every second with an acceptable ACK of window zero.
void ReleasedSocketAnsweredEverySecondEnds() {
	ReleasedZeroWindowEnds(true);
}


// The same with the peer that answers only the probes: the probe is the only thing the peer sends.
void ReleasedSocketAnsweredOnlyProbesEnds() {
	ReleasedZeroWindowEnds(false);
}


// RFC 9293 section 3.6.1 and our FIN-WAIT-2 limit for a released socket: the limit is 2 MSL after the later of the entry into FIN-WAIT-2 and
// the release, and no segment that arrives moves it. The FIN is acknowledged at 0, the release is at 10 s, and the peer sends an acceptable
// ACK every second from 11 s to 69 s. The connection is closed at 70 s, that is 60 s after the release, and not later.
void FinWait2OfReleasedSocketIgnoresArrivals() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	VHAL_CHECK(harness.connection.ShutdownSend() == ResultStatus::ok);
	harness.Take();
	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 1002U, "", 8192U), reset));
	VHAL_CHECK(harness.connection.State() == TcpState::finWait2);

	harness.now = 10000U;
	harness.connection.Release(harness.now);
	for (uint32 now = 11000U; now <= 69000U; now += 1000U) {
		harness.now = now;
		VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 1002U, "", 8192U), reset));
		harness.Take();
	}

	harness.now = 69999U;
	harness.connection.RunTimers(harness.now);
	VHAL_CHECK(harness.connection.State() == TcpState::finWait2);
	harness.now = 70000U;
	harness.connection.RunTimers(harness.now);
	VHAL_CHECK(harness.connection.State() == TcpState::closed);
}


// RFC 9293 section 3.8.6.1 (the probe at the time-out, and the byte of the probe is SND.UNA) and RFC 1122 section 4.2.2.17. The peer's window is
// zero and 100 bytes wait. The probe timer starts when the text waits with nothing outstanding, so the first probe is at 1000 ms and carries
// the byte 'x' at 1001; the next one comes after 2000 ms more, at 3000 ms. The peer then takes the byte of the second probe: its ACK of 1002
// moves SND.UNA over it, and the 99 bytes that are left go out at 1002, neither lost nor sent twice.
void ProbeTimingAndTheTakenByte() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 1001U, "", 0U), reset));
	VHAL_CHECK(harness.Write(std::string(100U, 'x')).IsOk());

	harness.now = 0U;
	VHAL_CHECK_EQ(harness.Take().size(), 0U);
	harness.now = 999U;
	VHAL_CHECK_EQ(harness.Take().size(), 0U);
	harness.now = 1000U;
	std::vector<TcpConnectionTest::Taken> first = harness.Take();
	VHAL_CHECK_EQ(first.size(), 1U);
	if (first.size() == 1U) {
		VHAL_CHECK_EQ(first[0].header.sequence, 1001U);
		VHAL_CHECK_EQ(first[0].data.size(), 1U);
		VHAL_CHECK(TcpConnectionTest::TextOf(first[0]) == "x");
	}

	harness.now = 1999U;
	VHAL_CHECK_EQ(harness.Take().size(), 0U);
	harness.now = 3000U;
	std::vector<TcpConnectionTest::Taken> second = harness.Take();
	VHAL_CHECK_EQ(second.size(), 1U);
	if (second.size() == 1U) {
		VHAL_CHECK_EQ(second[0].header.sequence, 1001U);
		VHAL_CHECK_EQ(second[0].data.size(), 1U);
	}

	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 1002U, "", 8192U), reset));
	std::vector<TcpConnectionTest::Taken> rest = harness.Take();
	VHAL_CHECK_EQ(rest.size(), 1U);
	if (rest.size() == 1U) {
		VHAL_CHECK_EQ(rest[0].header.sequence, 1002U);
		VHAL_CHECK(TcpConnectionTest::TextOf(rest[0]) == std::string(99U, 'x'));
		VHAL_CHECK_EQ(rest[0].header.flags, static_cast<uint8>(TcpSegment::flagAcknowledge | TcpSegment::flagPush));
	}
}


// RFC 1191 section 6.4: a smaller path MTU lowers the segment size, and SND.NXT goes back to SND.UNA so the data is sent again in smaller
// segments. No loss is counted: the congestion window is scaled by 300/536 (2144 becomes 1200), not cut to one segment, and no back-off
// happens. Two segments of 536 bytes are sent first. The size goes to 300: the four segments 300, 300, 300 and 172 go out at once, all as
// retransmissions. A size that is not smaller changes nothing.
void LowerSegmentSizeRestartsFromSndUna() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	VHAL_CHECK(harness.Write(std::string(1072U, 's')).IsOk());
	VHAL_CHECK_EQ(harness.Take().size(), 2U);

	harness.connection.LowerSegmentSize(300U);
	std::vector<TcpConnectionTest::Taken> again = harness.Take();
	VHAL_CHECK_EQ(again.size(), 4U);
	if (again.size() == 4U) {
		VHAL_CHECK_EQ(again[0].header.sequence, 1001U);
		VHAL_CHECK_EQ(again[0].data.size(), 300U);
		VHAL_CHECK_EQ(again[1].header.sequence, 1301U);
		VHAL_CHECK_EQ(again[2].header.sequence, 1601U);
		VHAL_CHECK_EQ(again[2].data.size(), 300U);
		VHAL_CHECK_EQ(again[3].header.sequence, 1901U);
		VHAL_CHECK_EQ(again[3].data.size(), 172U);
		VHAL_CHECK(again[0].retransmission);
	}

	harness.connection.LowerSegmentSize(536U);
	VHAL_CHECK_EQ(harness.Take().size(), 0U);
}


// RFC 1122 section 4.2.3.6: with keepAliveMs of 60 s, a connection that receives nothing for 60 s sends an empty segment with SEG.SEQ = SND.NXT
// - 1, which is 1000 here. The peer answers the first one at 60.5 s, so the next is due 60 s after that, at 120.5 s. The second one, unanswered,
// is repeated 10 s later, and the connection is given up 100 s after the first unanswered keep-alive, at 220.5 s, with connectionTimedOut.
void KeepAliveProbesAndGivesUp() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	TcpIp::TcpSocketSettings settings;
	settings.keepAliveMs = 60000U;
	Establish(harness, peer, settings);

	harness.now = 59999U;
	VHAL_CHECK_EQ(harness.Take().size(), 0U);
	harness.now = 60000U;
	std::vector<TcpConnectionTest::Taken> first = harness.Take();
	VHAL_CHECK_EQ(first.size(), 1U);
	if (first.size() == 1U) {
		VHAL_CHECK_EQ(first[0].header.sequence, 1000U);
		VHAL_CHECK_EQ(first[0].data.size(), 0U);
		VHAL_CHECK_EQ(first[0].header.flags, TcpSegment::flagAcknowledge);
	}

	TcpSegment reset;
	harness.now = 60500U;
	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 1001U, "", 8192U), reset));
	harness.now = 120499U;
	VHAL_CHECK_EQ(harness.Take().size(), 0U);
	harness.now = 120500U;
	VHAL_CHECK_EQ(harness.Take().size(), 1U);
	harness.now = 130500U;
	VHAL_CHECK_EQ(harness.Take().size(), 1U);

	harness.now = 220499U;
	harness.connection.RunTimers(harness.now);
	VHAL_CHECK(harness.connection.State() == TcpState::established);
	harness.now = 220500U;
	harness.connection.RunTimers(harness.now);
	VHAL_CHECK(harness.connection.State() == TcpState::closed);
	VHAL_CHECK(harness.connection.Status().error == ResultStatus::connectionTimedOut);
}


// RFC 5681 section 4.1: a connection that has sent no text for one retransmission time-out restarts its window at the initial window. The
// first 536-byte segment is acknowledged at 0, which grows the window to 2680 (five segments). At 10 s, with the time-out at its 200 ms floor,
// the window is cut to 2144 (four segments), so 3000 bytes are sent as four segments of 536 bytes: 2144 bytes in all.
void IdleConnectionRestartsTheWindow() {
	TcpConnectionTest::Harness harness(4096U);
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	VHAL_CHECK(harness.Write(std::string(536U, 'i')).IsOk());
	VHAL_CHECK_EQ(harness.Take().size(), 1U);
	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 1537U, "", 8192U), reset));

	harness.now = 10000U;
	VHAL_CHECK(harness.Write(std::string(3000U, 'j')).IsOk());
	std::vector<TcpConnectionTest::Taken> sent = harness.Take();
	VHAL_CHECK_EQ(sent.size(), 4U);
	std::size_t total = 0U;
	for (const TcpConnectionTest::Taken& item : sent) {
		total += item.data.size();
	}

	VHAL_CHECK_EQ(total, 2144U);
}


// RFC 6298 section 3 (Karn's algorithm): a round trip is not measured on a retransmitted segment. The segment of 0 is resent at 1000 ms after its
// time-out, and the time-out doubles to 2000 ms. Its ACK at 1100 ms gives no sample, so the timeout stays at 2000 ms. The next segment, sent at
// 1100 ms, expires at 3100 ms, and not earlier.
void RoundTripIsNotMeasuredOnRetransmission() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	VHAL_CHECK(harness.Write(std::string(536U, 'k')).IsOk());
	VHAL_CHECK_EQ(harness.Take().size(), 1U);

	harness.now = 1000U;
	VHAL_CHECK_EQ(harness.Take().size(), 1U);

	harness.now = 1100U;
	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 1537U, "", 8192U), reset));
	VHAL_CHECK(harness.Write(std::string(536U, 'm')).IsOk());
	VHAL_CHECK_EQ(harness.Take().size(), 1U);

	harness.now = 3099U;
	VHAL_CHECK_EQ(harness.Take().size(), 0U);
	harness.now = 3100U;
	std::vector<TcpConnectionTest::Taken> expired = harness.Take();
	VHAL_CHECK_EQ(expired.size(), 1U);
	if (expired.size() == 1U) {
		VHAL_CHECK_EQ(expired[0].header.sequence, 1537U);
		VHAL_CHECK(expired[0].retransmission);
	}
}


// RFC 6298 section 5.3: the timer restarts at an ACK of new data that leaves something outstanding. Two segments go out at 0 (1001 and 1537),
// and the first one is acknowledged at 500 ms. The handshake was a round trip of 0 ms here, and it is the first sample (RFC 6298 section 2.2
// takes the SYN as a measurement; RFC 6298 excludes only retransmitted segments, section 3). So after the handshake SRTT = 0 and RTTVAR = 0,
// and the data's round trip R = 500 ms gives SRTT = 62 and RTTVAR = 125 (section 2.3). The computed timeout 62 + 4 * 125 = 562 ms is below the
// 1 s floor, so the timeout is 1000 ms, and the timer restarts at 500 ms, due at 1500 ms. The second segment is sent again then, not before.
void RetransmitTimerRestartsAtAckOfNewData() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	VHAL_CHECK(harness.Write(std::string(1072U, 'z')).IsOk());
	VHAL_CHECK_EQ(harness.Take().size(), 2U);

	harness.now = 500U;
	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 1537U, "", 8192U), reset));

	harness.now = 1499U;
	VHAL_CHECK_EQ(harness.Take().size(), 0U);
	harness.now = 1500U;
	std::vector<TcpConnectionTest::Taken> expired = harness.Take();
	VHAL_CHECK_EQ(expired.size(), 1U);
	if (expired.size() == 1U) {
		VHAL_CHECK_EQ(expired[0].header.sequence, 1537U);
		VHAL_CHECK(expired[0].retransmission);
	}
}



// RFC 9293 section 3.8.6.1: the probe interval grows exponentially (SHLD-30), and the first probe comes one retransmission time-out after the
// window closed (SHLD-29). The probe leaves the retransmission timer alone (RFC 6298 section 5.5 backs off the retransmission timer only).
// The floor of the time-out is 1 s, and the window stays zero for 63 s, so the probes go out at 1, 3, 7, 15, 31 and 63 s: their intervals are
// 1, 2, 4, 8, 16 and 32 s. At 63 s the window opens, and the 100 bytes from 1001 go out and are lost. The retransmission time-out is still
// 1 s, since no probe backed it off, so the retransmission goes out at 64 s and not at 123 s.
void ZeroWindowProbesLeaveTheRetransmitTimeoutAlone() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 1001U, "", 0U), reset));
	VHAL_CHECK(harness.Write(std::string(100U, 'z')).IsOk());

	const uint32 probeTimes[6] = { 1000U, 3000U, 7000U, 15000U, 31000U, 63000U };
	uint32 probes = 0U;
	for (uint32 now = 0U; now <= 63000U; now += 1000U) {
		harness.now = now;
		std::vector<TcpConnectionTest::Taken> out = harness.Take();
		for (const TcpConnectionTest::Taken& item : out) {
			VHAL_CHECK_EQ(item.data.size(), 1U);
			VHAL_CHECK_EQ(item.header.sequence, 1001U);
			if (probes < 6U) {
				VHAL_CHECK_EQ(now, probeTimes[probes]);
			}

			probes++;
		}
	}

	VHAL_CHECK_EQ(probes, 6U);

	harness.now = 63000U;
	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 1001U, "", 8192U), reset));
	std::vector<TcpConnectionTest::Taken> sent = harness.Take();
	VHAL_CHECK_EQ(sent.size(), 1U);
	if (sent.size() == 1U) {
		VHAL_CHECK_EQ(sent[0].data.size(), 100U);
	}

	harness.now = 63999U;
	VHAL_CHECK_EQ(harness.Take().size(), 0U);
	harness.now = 64000U;
	std::vector<TcpConnectionTest::Taken> again = harness.Take();
	VHAL_CHECK_EQ(again.size(), 1U);
	if (again.size() == 1U) {
		VHAL_CHECK_EQ(again[0].header.sequence, 1001U);
		VHAL_CHECK_EQ(again[0].data.size(), 100U);
		VHAL_CHECK(again[0].retransmission);
	}
}


// The answer to a window probe is not a duplicate ACK. The byte of the probe lies outside the window that the peer offered, so it is not the
// outstanding data of RFC 5681 section 2, condition (a), and an answer that refuses it says nothing about a loss. The peer closes its window
// and answers the probes of 1, 3 and 7 s, which makes three equal ACKs. No recovery may start from them: when the window opens, the 100 bytes
// go out as one segment at 1001. With a recovery the first segment would be the retransmission of the probe's byte alone.
void ProbeAnswersAreNotDuplicateAcknowledgments() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 1001U, "", 0U), reset));
	VHAL_CHECK(harness.Write(std::string(100U, 'z')).IsOk());
	VHAL_CHECK_EQ(harness.Take().size(), 0U);

	const uint32 probeTimes[3] = { 1000U, 3000U, 7000U };
	for (uint32 time : probeTimes) {
		harness.now = time;
		std::vector<TcpConnectionTest::Taken> probe = harness.Take();
		VHAL_CHECK_EQ(probe.size(), 1U);
		VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 1001U, "", 0U), reset));
	}

	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 1001U, "", 8192U), reset));
	std::vector<TcpConnectionTest::Taken> sent = harness.Take();
	VHAL_CHECK_EQ(sent.size(), 1U);
	if (sent.size() == 1U) {
		VHAL_CHECK_EQ(sent[0].header.sequence, 1001U);
		VHAL_CHECK_EQ(sent[0].data.size(), 100U);
	}
}


// RFC 9293 section 3.8.6.2.1, rule 4: when the override timeout occurs, the sender sends data that the silly window rule holds back, and
// the segment is ordinary text, not a probe of one byte. The peer's window was 4000 and is now 100, and the Nagle rule holds 1000 bytes with
// nothing outstanding (the window is below half of Max(SND.WND) = 4000). Our ISS is 1000, the peer's 5000. At 1 s the override sends
// min(1000 bytes, the window 100, the segment size 536) = 100 bytes at 1001. The window still says 100, so the next 100 bytes wait. Their
// acknowledgment comes at 1 s, and the next override is one time-out later, at 2 s, with the next 100 bytes at 1101.
void OverrideTimeoutSendsTextNotAProbe() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	harness.limits = TcpIp::TcpConnection::TcpLimits();
	harness.Open(1000U);
	harness.Take();
	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsSynAck, 5000U, 1001U, "", 4000U), reset));
	harness.Take();
	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 1001U, "", 100U), reset));

	VHAL_CHECK(harness.Write(std::string(1000U, 'q')).IsOk());
	harness.now = 0U;
	VHAL_CHECK_EQ(harness.Take().size(), 0U);
	harness.now = 999U;
	VHAL_CHECK_EQ(harness.Take().size(), 0U);
	harness.now = 1000U;
	std::vector<TcpConnectionTest::Taken> first = harness.Take();
	VHAL_CHECK_EQ(first.size(), 1U);
	if (first.size() == 1U) {
		VHAL_CHECK_EQ(first[0].header.sequence, 1001U);
		VHAL_CHECK_EQ(first[0].data.size(), 100U);
		VHAL_CHECK(!first[0].retransmission);
	}

	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 1101U, "", 100U), reset));
	VHAL_CHECK_EQ(harness.Take().size(), 0U);
	harness.now = 1999U;
	VHAL_CHECK_EQ(harness.Take().size(), 0U);
	harness.now = 2000U;
	std::vector<TcpConnectionTest::Taken> second = harness.Take();
	VHAL_CHECK_EQ(second.size(), 1U);
	if (second.size() == 1U) {
		VHAL_CHECK_EQ(second[0].header.sequence, 1101U);
		VHAL_CHECK_EQ(second[0].data.size(), 100U);
	}
}


// RFC 9293 section 3.6.1 and RFC 1122 section 4.2.3.5 with the give-up time of this implementation: a released connection in FIN-WAIT-1 gives up
// giveUpMs after the release when nothing was ever outstanding, whether or not a timer runs. Here the link refuses every frame, so the FIN is
// never sent and no timer runs. The release is at 5 s, so the connection is still open at 104999 ms and closed with connectionTimedOut at
// 105000 ms. In LAST-ACK (the peer's FIN came first and the release queued ours) the same holds.
void ReleasedConnectionGivesUpWithoutATimer() {
	{
		TcpConnectionTest::Harness harness;
		TcpConnectionTest::Peer peer;
		Establish(harness, peer);
		harness.now = 5000U;
		harness.connection.Release(harness.now);
		VHAL_CHECK(harness.connection.State() == TcpState::finWait1);
		harness.connection.RunTimers(104999U);
		VHAL_CHECK(harness.connection.State() == TcpState::finWait1);
		harness.connection.RunTimers(105000U);
		VHAL_CHECK(harness.connection.State() == TcpState::closed);
		VHAL_CHECK(harness.connection.Status().error == ResultStatus::connectionTimedOut);
	}

	{
		TcpConnectionTest::Harness harness;
		TcpConnectionTest::Peer peer;
		Establish(harness, peer);
		TcpSegment reset;
		VHAL_CHECK(!harness.Deliver(peer.Segment(static_cast<uint8>(TcpSegment::flagFin | TcpSegment::flagAcknowledge), 5001U, 1001U, "", 8192U), reset));
		VHAL_CHECK(harness.connection.State() == TcpState::closeWait);
		harness.now = 5000U;
		harness.connection.Release(harness.now);
		VHAL_CHECK(harness.connection.State() == TcpState::lastAck);
		harness.connection.RunTimers(104999U);
		VHAL_CHECK(harness.connection.State() == TcpState::lastAck);
		harness.connection.RunTimers(105000U);
		VHAL_CHECK(harness.connection.State() == TcpState::closed);
		VHAL_CHECK(harness.connection.Status().error == ResultStatus::connectionTimedOut);
	}
}


// RFC 6298 section 5.5 and the give-up time of this implementation: a soft error (RFC 1122 section 4.2.3.9) is kept for the time-out only while
// the connection is stuck. Here a soft error is stored at 0 with 100 bytes in flight, and the peer acknowledges them at once, so SND.UNA moves and
// the connection recovers. The next 100 bytes are then in flight and nothing comes back. At 100 s the give-up time has passed, and the error
// reported is connectionTimedOut: the soft error of an hour before no longer counts.
void SoftErrorIsForgottenWhenSndUnaMoves() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	VHAL_CHECK(harness.Write(std::string(100U, 's')).IsOk());
	VHAL_CHECK_EQ(harness.Take().size(), 1U);
	harness.connection.SoftError(ResultStatus::networkIsUnreachable);

	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 1101U, "", 8192U), reset));
	VHAL_CHECK(harness.Write(std::string(100U, 't')).IsOk());
	VHAL_CHECK_EQ(harness.Take().size(), 1U);

	harness.connection.RunTimers(100000U);
	VHAL_CHECK(harness.connection.State() == TcpState::closed);
	VHAL_CHECK(harness.connection.Status().error == ResultStatus::connectionTimedOut);
}


// RFC 1122 section 4.2.3.6: only a segment that passes the sequence check restarts the keep-alive clock. The
// connection is established at 0 with a keep-alive after 1000 ms without a segment. An unacceptable segment at 900 (SEQ 90000, outside the window)
// is answered with an ACK and starts nothing, so the keep-alive is due at 1000, not at 1900. It has SEQ = SND.NXT - 1 = 1000 and no data.
void UnacceptableSegmentDoesNotRestartTheKeepAlive() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	TcpIp::TcpSocketSettings settings;
	settings.keepAliveMs = 1000U;
	Establish(harness, peer, settings);

	TcpSegment reset;
	harness.now = 900U;
	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 90000U, 1001U, "", 8192U), reset));
	VHAL_CHECK_EQ(harness.Take().size(), 1U);

	harness.now = 999U;
	VHAL_CHECK_EQ(harness.Take().size(), 0U);

	harness.now = 1000U;
	std::vector<TcpConnectionTest::Taken> probe = harness.Take();
	VHAL_CHECK_EQ(probe.size(), 1U);
	if (probe.size() == 1U) {
		VHAL_CHECK_EQ(probe[0].header.sequence, 1000U);
		VHAL_CHECK_EQ(probe[0].data.size(), 0U);
	}
}


// RFC 1122 section 4.2.3.9: a soft error is reported when the connection gives up, in place of connectionTimedOut. 100 bytes are outstanding from 0,
// the soft error networkIsUnreachable is stored, and at 100 s the give-up time has passed without progress, so the connection closes with that error.
void SoftErrorReplacesTheTimeoutAtGiveUp() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	VHAL_CHECK(harness.Write(std::string(100U, 's')).IsOk());
	VHAL_CHECK_EQ(harness.Take().size(), 1U);
	harness.connection.SoftError(ResultStatus::networkIsUnreachable);

	harness.now = 100000U;
	VHAL_CHECK_EQ(harness.Take().size(), 0U);
	VHAL_CHECK(harness.connection.State() == TcpState::closed);
	VHAL_CHECK(harness.connection.Status().error == ResultStatus::networkIsUnreachable);
}


// RFC 1191 section 6.4 and LowerSegmentSize: a size that is not smaller changes nothing. The 1000 bytes written go out as one segment of 536 bytes
// (the 464 bytes behind it wait under the Nagle rule). LowerSegmentSize(600) and LowerSegmentSize(536) send nothing. A smaller size of 100 sends the
// data again from SEQ 1001 in segments of 100 bytes, as retransmissions.
void LowerSegmentSizeOnlyWhenSmaller() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	VHAL_CHECK(harness.Write(std::string(1000U, 'l')).IsOk());
	VHAL_CHECK_EQ(harness.Take().size(), 1U);

	harness.connection.LowerSegmentSize(600U);
	VHAL_CHECK_EQ(harness.Take().size(), 0U);
	harness.connection.LowerSegmentSize(536U);
	VHAL_CHECK_EQ(harness.Take().size(), 0U);

	harness.connection.LowerSegmentSize(100U);
	std::vector<TcpConnectionTest::Taken> again = harness.Take();
	VHAL_CHECK(again.size() >= 1U);
	if (again.size() >= 1U) {
		VHAL_CHECK_EQ(again[0].header.sequence, 1001U);
		VHAL_CHECK_EQ(again[0].data.size(), 100U);
		VHAL_CHECK(again[0].retransmission);
	}
}


// RFC 9293 section 3.8.6.1 for the give-up time: an unacceptable segment starts nothing. 100 bytes are
// outstanding from 0. Unacceptable ACKs (SEQ 90000) at 50 s and at 90 s are answered and restart nothing, so the give-up at 100 s still comes, with
// connectionTimedOut.
void UnacceptableSegmentsDoNotRestartTheGiveUpTime() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	VHAL_CHECK(harness.Write(std::string(100U, 'g')).IsOk());
	VHAL_CHECK_EQ(harness.Take().size(), 1U);

	TcpSegment reset;
	harness.now = 50000U;
	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 90000U, 1001U, "", 8192U), reset));
	harness.now = 90000U;
	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 90000U, 1001U, "", 8192U), reset));

	harness.now = 100000U;
	VHAL_CHECK_EQ(harness.Take().size(), 0U);
	VHAL_CHECK(harness.connection.State() == TcpState::closed);
	VHAL_CHECK(harness.connection.Status().error == ResultStatus::connectionTimedOut);
}


// RFC 6298 section 2.2 and 2.3: the round trip of a SYN that was not sent again is the first sample. The SYN goes
// out at 0 and the SYN,ACK comes at 300 ms, so SRTT is 300, RTTVAR is 150 and the time-out is 300 + 4 * 150 = 900 ms, above the minimum of 200 ms. The
// data written at 300 goes out at once, and its time-out is 900 ms later, at 1200: nothing is resent at 1199, and the segment at 1001 is resent at 1200.
void FirstRoundTripIsTheSynSample() {
	TcpConnectionTest::Harness harness;
	harness.limits.minimumRetransmitMs = 200U;
	TcpConnectionTest::Peer peer;
	harness.Open(1000U);
	harness.Take();

	harness.now = 300U;
	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(static_cast<uint8>(TcpSegment::flagSyn | TcpSegment::flagAcknowledge), 5000U, 1001U, "", 8192U), reset));
	harness.Take();

	VHAL_CHECK(harness.Write(std::string(100U, 'r')).IsOk());
	VHAL_CHECK_EQ(harness.Take().size(), 1U);

	harness.now = 1199U;
	VHAL_CHECK_EQ(harness.Take().size(), 0U);

	harness.now = 1200U;
	std::vector<TcpConnectionTest::Taken> resent = harness.Take();
	VHAL_CHECK_EQ(resent.size(), 1U);
	if (resent.size() == 1U) {
		VHAL_CHECK_EQ(resent[0].header.sequence, 1001U);
		VHAL_CHECK_EQ(resent[0].data.size(), 100U);
		VHAL_CHECK(resent[0].retransmission);
	}
}


// RFC 5961 section 5.2 and RFC 9293 section 3.10.7.4, fifth step: an ACK may lie past SND.NXT after a
// time-out, since the time-out sets SND.NXT back to SND.UNA. Two segments of 536 bytes are sent at 0. At 1000 the time-out resends the first one
// (SND.NXT becomes 1537), and the ACK of 2073 at the same time acknowledges both old segments: it is accepted, it is below sendMaximum, and SND.NXT
// moves up to 2073. Nothing is sent after it, and the next 100 bytes go out at SEQ 2073.
void AckBeyondSndNxtAfterATimeOutMovesSndNxtUp() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	VHAL_CHECK(harness.Write(std::string(1072U, 'x')).IsOk());
	VHAL_CHECK_EQ(harness.Take().size(), 2U);

	harness.now = 1000U;
	std::vector<TcpConnectionTest::Taken> resent = harness.Take();
	VHAL_CHECK_EQ(resent.size(), 1U);
	if (resent.size() == 1U) {
		VHAL_CHECK_EQ(resent[0].header.sequence, 1001U);
		VHAL_CHECK(resent[0].retransmission);
	}

	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 2073U, "", 8192U), reset));
	VHAL_CHECK_EQ(harness.Take().size(), 0U);
	VHAL_CHECK(harness.connection.State() == TcpState::established);

	VHAL_CHECK(harness.Write(std::string(100U, 'n')).IsOk());
	std::vector<TcpConnectionTest::Taken> next = harness.Take();
	VHAL_CHECK_EQ(next.size(), 1U);
	if (next.size() == 1U) {
		VHAL_CHECK_EQ(next[0].header.sequence, 2073U);
		VHAL_CHECK_EQ(next[0].data.size(), 100U);
		VHAL_CHECK(!next[0].retransmission);
	}
}


// RFC 6582 section 3.2 step 3: inside a recovery the retransmission timer restarts only at the first partial acknowledgment. Three segments of 536
// bytes are sent at 0 (SEQ 1001, 1537 and 2073, ending at 2609), so the timer is due at 1000 (the initial time-out, the minimum). The ring holds
// 2048 bytes, so 1608 bytes are written. Three duplicate ACKs of 1001 at 0 start the recovery and resend the head, 1001. The first partial ACK, of
// 1537, at 100 restarts the timer, due at 1100, and resends 1537. The second partial ACK, of 2073, at 200 does not restart it, so the time-out still
// falls at 1100, and it resends 2073 (536 bytes) with the window of one segment that a time-out leaves (RFC 5681 section 3.1).
void PartialAcknowledgmentRestartsTheTimerOnce() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	VHAL_CHECK(harness.Write(std::string(1608U, 'p')).IsOk());
	VHAL_CHECK_EQ(harness.Take().size(), 3U);

	TcpSegment reset;
	for (int count = 0; count < 3; count++) {
		VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 1001U, "", 8192U), reset));
	}

	std::vector<TcpConnectionTest::Taken> head = harness.Take();
	VHAL_CHECK_EQ(head.size(), 1U);
	if (head.size() == 1U) {
		VHAL_CHECK_EQ(head[0].header.sequence, 1001U);
		VHAL_CHECK(head[0].retransmission);
	}

	harness.now = 100U;
	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 1537U, "", 8192U), reset));
	std::vector<TcpConnectionTest::Taken> first = harness.Take();
	VHAL_CHECK_EQ(first.size(), 1U);
	if (first.size() == 1U) {
		VHAL_CHECK_EQ(first[0].header.sequence, 1537U);
		VHAL_CHECK(first[0].retransmission);
	}

	harness.now = 200U;
	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 2073U, "", 8192U), reset));
	std::vector<TcpConnectionTest::Taken> second = harness.Take();
	VHAL_CHECK_EQ(second.size(), 1U);
	if (second.size() == 1U) {
		VHAL_CHECK_EQ(second[0].header.sequence, 2073U);
		VHAL_CHECK(second[0].retransmission);
	}

	harness.now = 1099U;
	VHAL_CHECK_EQ(harness.Take().size(), 0U);

	harness.now = 1100U;
	std::vector<TcpConnectionTest::Taken> timeOut = harness.Take();
	VHAL_CHECK_EQ(timeOut.size(), 1U);
	if (timeOut.size() == 1U) {
		VHAL_CHECK_EQ(timeOut[0].header.sequence, 2073U);
		VHAL_CHECK_EQ(timeOut[0].data.size(), 536U);
		VHAL_CHECK(timeOut[0].retransmission);
	}
}


}


// RFC 9293 section 3.8.6.1: the byte of a probe is not taken until the peer acknowledges it, so while the probe timer runs SND.NXT is 1001 and an
// ACK that is owed carries SEG.SEQ = SND.NXT, not the sendMaximum of 1002 that the probe moved. The peer's window stays zero, and it sends one byte
// 'x' at 5001 at 1000 ms, so the delayed ACK is due at 1200 ms with the acknowledgment 5002 and the sequence 1001.
void AckWhileProbingCarriesSndNxt() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 1001U, "", 0U), reset));
	VHAL_CHECK(harness.Write(std::string(6U, 'x')).IsOk());

	harness.now = 0U;
	VHAL_CHECK_EQ(harness.Take().size(), 0U);
	harness.now = 1000U;
	std::vector<TcpConnectionTest::Taken> probe = harness.Take();
	VHAL_CHECK_EQ(probe.size(), 1U);
	if (probe.size() == 1U) {
		VHAL_CHECK_EQ(probe[0].header.sequence, 1001U);
		VHAL_CHECK_EQ(probe[0].data.size(), 1U);
	}

	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 1001U, "x", 0U), reset));
	harness.now = 1199U;
	VHAL_CHECK_EQ(harness.Take().size(), 0U);
	harness.now = 1200U;
	std::vector<TcpConnectionTest::Taken> ack = harness.Take();
	VHAL_CHECK_EQ(ack.size(), 1U);
	if (ack.size() == 1U) {
		VHAL_CHECK_EQ(ack[0].header.sequence, 1001U);
		VHAL_CHECK_EQ(ack[0].header.acknowledgment, 5002U);
		VHAL_CHECK_EQ(ack[0].data.size(), 0U);
	}
}


// RFC 9293 section 3.8.6.2.1: a segment that starts with a retransmission (text below sendMaximum, here the probed byte at 1001) is sent without
// the Nagle and silly window rules, but the new bytes past sendMaximum are judged by the rules. After the probe at 1000 ms, sendMaximum is 1002.
// The peer's window opens to 3 with ACK 1001. Only the probed byte is sent, as a retransmission of one byte; the two new bytes that the window
// would allow stay in the ring, since nothing is outstanding and their Nagle bracket is closed by the byte in flight.
void RetransmittedByteIsSentAloneBeforeNewBytes() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 1001U, "", 0U), reset));
	VHAL_CHECK(harness.Write(std::string(1000U, 'p')).IsOk());
	harness.now = 0U;
	VHAL_CHECK_EQ(harness.Take().size(), 0U);
	harness.now = 1000U;
	std::vector<TcpConnectionTest::Taken> probe = harness.Take();
	VHAL_CHECK_EQ(probe.size(), 1U);

	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 1001U, "", 3U), reset));
	std::vector<TcpConnectionTest::Taken> sent = harness.Take();
	VHAL_CHECK_EQ(sent.size(), 1U);
	if (sent.size() == 1U) {
		VHAL_CHECK_EQ(sent[0].header.sequence, 1001U);
		VHAL_CHECK_EQ(sent[0].data.size(), 1U);
		VHAL_CHECK(sent[0].retransmission);
	}
}


// RFC 9293 section 3.8.6.1 and RFC 5681 section 4.1: one time-out without text sent restarts the congestion window. The connection has grown its
// window to 2680 bytes (the initial 2144 and one segment of slow start for the ACK of 1072 bytes), and it is idle from 0 to 1000 ms, which is one
// time-out with the floor of 1 s. Then 3000 bytes wait: the window has restarted to 2144 bytes, so four segments of 536 go out, not five.
void IdleRestartIsDueAtOneTimeout() {
	TcpConnectionTest::Harness harness(4096U);
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	TcpSegment reset;
	VHAL_CHECK(harness.Write(std::string(1072U, 'i')).IsOk());
	VHAL_CHECK_EQ(harness.Take().size(), 2U);
	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 2073U, "", 8192U), reset));
	VHAL_CHECK_EQ(harness.Take().size(), 0U);

	harness.now = 1000U;
	VHAL_CHECK(harness.Write(std::string(3000U, 'j')).IsOk());
	std::vector<TcpConnectionTest::Taken> sent = harness.Take();
	VHAL_CHECK_EQ(sent.size(), 4U);
	std::size_t total = 0U;
	for (const TcpConnectionTest::Taken& item : sent) {
		total += item.data.size();
	}

	VHAL_CHECK_EQ(total, 2144U);
}


// Polls the connection every 60 s, from 60 s to 2^31 + 60 s, and returns the first poll at which it is closed, or 0 when none closes it. The
// poll grid is coarse, so the time that a timer takes is read from the grid, not from the connection.
uint32 FirstClosedPoll(TcpConnectionTest::Harness& harness) {
	for (uint64 at = 60000U; at <= 0x80000000ULL + 60000ULL; at += 60000U) {
		harness.now = static_cast<uint32>(at);
		harness.connection.RunTimers(harness.now);
		if (harness.connection.State() == TcpIp::TcpState::closed) {
			return harness.now;
		}
	}

	return 0U;
}


// The largest give-up time of the builder, 0x7FFFFFFF ms. A zero window with ten bytes to send, from the peer's SYN,ACK at time 0, is given up
// at the first poll after 0x7FFFFFFF ms, and not before. Ticks::Elapsed holds for an interval only at a poll that comes before the counter wraps,
// so with an interval near 2^32 nothing would ever fire (RFC 9293 section 3.8.6.1).
void ZeroWindowIsGivenUpAtTheLargestGiveUpTime() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	harness.limits.giveUpMs = 0x7FFFFFFFU;
	harness.Open(1000U);
	VHAL_CHECK_EQ(harness.Take().size(), 1U);
	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(static_cast<uint8>(TcpSegment::flagSyn | TcpSegment::flagAcknowledge), 5000U, 1001U, "", 0U), reset));
	VHAL_CHECK_EQ(harness.Write(std::string(10U, 'x')).Value(), 10U);
	harness.Take();

	uint32 closedAt = FirstClosedPoll(harness);
	VHAL_CHECK(closedAt >= 0x7FFFFFFFU);
	VHAL_CHECK(closedAt - 0x7FFFFFFFU < 60000U);
}


// The largest connect timeout of the builder's range, 0x7FFFFFFF ms: a SYN that no one answers fails at the first poll after it.
void UnansweredSynFailsAtTheLargestConnectTimeout() {
	TcpConnectionTest::Harness harness;
	TcpIp::TcpSocketSettings settings;
	settings.connectTimeoutMs = 0x7FFFFFFFU;
	harness.Open(1000U, settings);
	VHAL_CHECK_EQ(harness.Take().size(), 1U);

	uint32 closedAt = FirstClosedPoll(harness);
	VHAL_CHECK(closedAt >= 0x7FFFFFFFU);
	VHAL_CHECK(closedAt - 0x7FFFFFFFU < 60000U);
	VHAL_CHECK(harness.connection.State() == TcpIp::TcpState::closed);
}


// The largest maximum segment lifetime of the builder, 0x3FFFFFFF ms, so that 2 MSL fits in 32 bits. The peer's FIN is taken at 10 ms, which
// starts TIME-WAIT, and it lasts 2 MSL: the state is still TIME-WAIT one millisecond before 10 ms + 2 MSL, and closed at that time.
void TimeWaitEndsTwoLifetimesAfterTheLargestLifetime() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	harness.limits.maximumSegmentLifetimeMs = 0x3FFFFFFFU;
	harness.Open(1000U);
	harness.Take();
	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(static_cast<uint8>(TcpSegment::flagSyn | TcpSegment::flagAcknowledge), 5000U, 1001U, "", 8192U), reset));
	harness.Take();
	VHAL_CHECK(harness.connection.ShutdownSend() == ResultStatus::ok);
	VHAL_CHECK_EQ(harness.Take().size(), 1U);

	harness.now = 5U;
	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 1002U, "", 8192U), reset));
	harness.now = 10U;
	VHAL_CHECK(!harness.Deliver(peer.Segment(static_cast<uint8>(TcpSegment::flagFin | TcpSegment::flagAcknowledge), 5001U, 1002U, "", 8192U), reset));
	VHAL_CHECK(harness.connection.State() == TcpIp::TcpState::timeWait);

	harness.now = 10U + 0x7FFFFFFEU - 1U;
	harness.connection.RunTimers(harness.now);
	VHAL_CHECK(harness.connection.State() == TcpIp::TcpState::timeWait);
	harness.now = 10U + 0x7FFFFFFEU;
	harness.connection.RunTimers(harness.now);
	VHAL_CHECK(harness.connection.State() == TcpIp::TcpState::closed);
}


// After a time-out SND.NXT goes back to SND.UNA, and the bytes from there up to the highest number sent are still in flight: an ICMP error that
// quotes one of them is about a segment of ours (RFC 5927 section 4.1, with sendMaximum as the bound). Two segments of 536 bytes go out at 1000 ms.
// At 2000 ms the time-out sends the first of them again, so SND.NXT is 1537 and the highest number sent is 2073. The number 1600 lies between the
// two and is in flight; 1000 lies before SND.UNA, and 2073 is the highest number sent, and neither is in flight.
void QuotedNumberBetweenSndNxtAndTheHighestSentIsInFlight() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);
	harness.now = 1000U;
	std::string text(1072, 'x');
	VHAL_CHECK(harness.Write(text).IsOk());
	VHAL_CHECK_EQ(harness.Take().size(), 2U);
	harness.now = 2000U;
	VHAL_CHECK_EQ(harness.Take().size(), 1U);
	VHAL_CHECK(harness.connection.QuotedSequenceInFlight(1600U));
	VHAL_CHECK(!harness.connection.QuotedSequenceInFlight(1000U));
	VHAL_CHECK(!harness.connection.QuotedSequenceInFlight(2073U));
}


int main() {
	QuotedNumberBetweenSndNxtAndTheHighestSentIsInFlight();
	ZeroWindowIsGivenUpAtTheLargestGiveUpTime();
	UnansweredSynFailsAtTheLargestConnectTimeout();
	TimeWaitEndsTwoLifetimesAfterTheLargestLifetime();
	AckWhileProbingCarriesSndNxt();
	RetransmittedByteIsSentAloneBeforeNewBytes();
	IdleRestartIsDueAtOneTimeout();
	PartialAcknowledgmentRestartsTheTimerOnce();
	UnacceptableSegmentDoesNotRestartTheKeepAlive();
	SoftErrorReplacesTheTimeoutAtGiveUp();
	LowerSegmentSizeOnlyWhenSmaller();
	UnacceptableSegmentsDoNotRestartTheGiveUpTime();
	FirstRoundTripIsTheSynSample();
	AckBeyondSndNxtAfterATimeOutMovesSndNxtUp();
	ReleasedConnectionGivesUpWithoutATimer();
	SoftErrorIsForgottenWhenSndUnaMoves();
	ZeroWindowProbesLeaveTheRetransmitTimeoutAlone();
	ProbeAnswersAreNotDuplicateAcknowledgments();
	OverrideTimeoutSendsTextNotAProbe();
	UnacceptableFinDoesNotRestartTimeWait();
	IdleConnectionDoesNotGiveUpAtItsNextSegment();
	PeerAnsweringProbesIsKept();
	PeerSendingOnlyItsOwnDataDoesNotKeepOurDataAlive();
	ReleasedSocketAnsweredEverySecondEnds();
	ReleasedSocketAnsweredOnlyProbesEnds();
	FinWait2OfReleasedSocketIgnoresArrivals();
	ProbeTimingAndTheTakenByte();
	LowerSegmentSizeRestartsFromSndUna();
	KeepAliveProbesAndGivesUp();
	IdleConnectionRestartsTheWindow();
	RoundTripIsNotMeasuredOnRetransmission();
	RetransmitTimerRestartsAtAckOfNewData();
	return VhalCheck::Finish("TestTcpConnectionTimers");
}
