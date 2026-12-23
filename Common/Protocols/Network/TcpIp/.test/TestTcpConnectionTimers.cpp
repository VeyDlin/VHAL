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


}


int main() {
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
