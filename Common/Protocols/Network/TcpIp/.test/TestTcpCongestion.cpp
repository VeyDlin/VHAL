#include <VhalCheck.h>
#include <Protocols/Network/TcpIp/TcpCongestion.h>
#include <Utilities/DataTypes.h>


// The congestion window of RFC 5681 and the recovery of RFC 6582. The segment size is 1000 bytes in the scenarios, so the numbers in the
// comments are bytes. The recovery scenarios take the initial sequence number as a parameter and run twice: once with 5000 and once with
// 0xFFFFFF00, so that the data sequence numbers wrap past 2^32 in the second run. The values must be the same in both runs.
using TcpIp::TcpCongestion;


// The initial window of RFC 5681 section 3.1: 4 segments for an SMSS of 1095 bytes or less, 3 for up to 2190 bytes and 2 above that. Here the
// values are 4 * 1095 = 4380, 3 * 1460 = 4380 and 4 * 536 = 2144 bytes.
static void InitialWindowFollowsRfc5681() {
	TcpCongestion congestion;

	congestion.Reset(1460, 1000U, false);
	VHAL_CHECK_EQ(congestion.Window(), 4380U);

	congestion.Reset(1095, 1000U, false);
	VHAL_CHECK_EQ(congestion.Window(), 4380U);

	congestion.Reset(536, 1000U, false);
	VHAL_CHECK_EQ(congestion.Window(), 2144U);

	congestion.Reset(4000, 1000U, false);
	VHAL_CHECK_EQ(congestion.Window(), 8000U);
}


// A lost SYN or SYN/ACK leaves one segment of at most SMSS bytes as the initial window (RFC 5681 section 3.1).
static void SynLossLeavesOneSegment() {
	TcpCongestion congestion;
	congestion.Reset(1460, 1000U, true);
	VHAL_CHECK_EQ(congestion.Window(), 1460U);
}


// In slow start the window grows by the bytes acknowledged, at most one SMSS per ACK (RFC 5681 equation 2). After a time-out the window is one
// segment (RFC 5681 section 3.1), and ssthresh is max(FlightSize / 2, 2 * SMSS) = max(8000 / 2, 2000) = 4000. An ACK of 3000 bytes then
// adds one SMSS, not 3000: 1000 + 1000 = 2000.
static void SlowStartGrowsByAtMostOneSegmentPerAck() {
	TcpCongestion congestion;
	congestion.Reset(1000, 0U, false);
	congestion.Timeout(8000U, 8000U, true);
	VHAL_CHECK_EQ(congestion.Window(), 1000U);

	congestion.NewDataAcknowledged(3000U, 3000U, 0U);
	VHAL_CHECK_EQ(congestion.Window(), 2000U);
}


// The window reaches ssthresh and then grows by one SMSS for each cwnd of bytes acknowledged (RFC 5681 section 3.1, the counting of bytes).
// The time-out with a flight of 8000 bytes sets ssthresh to 4000, so the window grows 1000 bytes per ACK up to 4000, then 1000 more after
// four ACKs of 1000 bytes each.
static void AvoidanceCountsBytesAfterSsthresh() {
	TcpCongestion congestion;
	congestion.Reset(1000, 0U, false);
	congestion.Timeout(8000U, 8000U, true);

	congestion.NewDataAcknowledged(1000U, 1000U, 0U);
	VHAL_CHECK_EQ(congestion.Window(), 2000U);
	congestion.NewDataAcknowledged(1000U, 2000U, 0U);
	VHAL_CHECK_EQ(congestion.Window(), 3000U);
	congestion.NewDataAcknowledged(1000U, 3000U, 0U);
	VHAL_CHECK_EQ(congestion.Window(), 4000U);

	congestion.NewDataAcknowledged(1000U, 4000U, 0U);
	VHAL_CHECK_EQ(congestion.Window(), 4000U);
	congestion.NewDataAcknowledged(1000U, 5000U, 0U);
	VHAL_CHECK_EQ(congestion.Window(), 4000U);
	congestion.NewDataAcknowledged(1000U, 6000U, 0U);
	VHAL_CHECK_EQ(congestion.Window(), 4000U);
	congestion.NewDataAcknowledged(1000U, 7000U, 0U);
	VHAL_CHECK_EQ(congestion.Window(), 5000U);
}


// ssthresh is never below 2 SMSS. A flight of 1000 gives max(500, 2000) = 2000, so the window of 1000 is in slow start and grows by the 500
// bytes of each ACK: 1500, then 2000. With a threshold of 500 the first ACK would count bytes instead and leave the window at 1000.
static void SsthreshIsAtLeastTwoSegments() {
	TcpCongestion congestion;
	congestion.Reset(1000, 0U, false);
	congestion.Timeout(1000U, 1000U, true);

	congestion.NewDataAcknowledged(500U, 500U, 0U);
	VHAL_CHECK_EQ(congestion.Window(), 1500U);
	congestion.NewDataAcknowledged(500U, 1000U, 0U);
	VHAL_CHECK_EQ(congestion.Window(), 2000U);
	congestion.NewDataAcknowledged(500U, 1500U, 0U);
	VHAL_CHECK_EQ(congestion.Window(), 2000U);
}


// Idle restarts from the smaller of the initial window and cwnd (RFC 5681 section 4.1). After a grown window of 5000 bytes the restart window
// is min(4000, 5000) = 4000, and after a time-out the window of 1000 bytes stays 1000.
static void IdleRestartsFromTheInitialWindow() {
	TcpCongestion congestion;
	congestion.Reset(1000, 0U, false);
	congestion.NewDataAcknowledged(1000U, 1000U, 0U);
	VHAL_CHECK_EQ(congestion.Window(), 5000U);
	congestion.Idle();
	VHAL_CHECK_EQ(congestion.Window(), 4000U);

	congestion.Timeout(1000U, 1000U, true);
	congestion.Idle();
	VHAL_CHECK_EQ(congestion.Window(), 1000U);
}


// A smaller segment size scales the window by the ratio of the sizes (RFC 5681 section 3.1, the path MTU). A window of 4000 bytes at 1000
// bytes per segment is 2000 bytes at 500.
static void ASmallerSegmentSizeScalesTheWindow() {
	TcpCongestion congestion;
	congestion.Reset(1000, 0U, false);
	congestion.SegmentSizeChanged(500);
	VHAL_CHECK_EQ(congestion.Window(), 2000U);
}


// The first data segment is fast retransmitted (a deliberate departure from step 1 of RFC 6582 section 3.2, see Reset). Worked with SMSS 1000:
// the segments at base + 1, + 1001, + 2001 and + 3001 are sent, so the flight is 4000 and highestSent is base + 4001. The first segment is lost,
// so the receiver acknowledges base + 1 three times. recover is base - 1, and ack - 1 = base is after it, so the third duplicate starts the
// recovery: ssthresh = max(4000 / 2, 2000) = 2000, the window is 2000 + 3000 = 5000, and the retransmission is due.
static void ThreeDuplicatesOfTheFirstSegmentStartARecovery(uint32 base) {
	TcpCongestion congestion;
	congestion.Reset(1000, base, false);

	uint32 unacknowledged = base + 1U;
	VHAL_CHECK(!congestion.DuplicateAcknowledgment(unacknowledged, 4000U, base + 4001U));
	VHAL_CHECK(!congestion.DuplicateAcknowledgment(unacknowledged, 4000U, base + 4001U));
	VHAL_CHECK(congestion.DuplicateAcknowledgment(unacknowledged, 4000U, base + 4001U));
	VHAL_CHECK_EQ(congestion.Window(), 5000U);
	VHAL_CHECK(congestion.RetransmitRequested());
}


// After a time-out, three duplicates that do not cover more than recover start nothing (RFC 6582 section 4). Worked with SMSS 1000: the time-out
// with a flight of 4000 and highestSent base + 4001 sets recover to base + 4000. The duplicates acknowledge base + 1, and ack - 1 = base is not
// after base + 4000, so no recovery starts: no retransmission is due, and the window is the loss window of 1000 bytes.
static void ThreeDuplicatesAfterATimeoutThatDoNotCoverRecoverStartNothing(uint32 base) {
	TcpCongestion congestion;
	congestion.Reset(1000, base, false);
	congestion.Timeout(4000U, base + 4001U, true);

	uint32 unacknowledged = base + 1U;
	VHAL_CHECK(!congestion.DuplicateAcknowledgment(unacknowledged, 4000U, base + 4001U));
	VHAL_CHECK(!congestion.DuplicateAcknowledgment(unacknowledged, 4000U, base + 4001U));
	VHAL_CHECK(!congestion.DuplicateAcknowledgment(unacknowledged, 4000U, base + 4001U));
	VHAL_CHECK(!congestion.RetransmitRequested());
	VHAL_CHECK_EQ(congestion.Window(), 1000U);
}


// The limited transmit of the first two duplicates is not in ssthresh (RFC 5681 section 3.2 step 2). Worked with SMSS 1000 and cwnd 4000: the
// flight is 4000 at the first duplicate, 5000 at the second and 6000 at the third, and the window is 5000, 6000 and then the entry. The third
// duplicate takes min(6000, 4000) = 4000 as FlightSize, so ssthresh = max(4000 / 2, 2000) = 2000 and the window is 2000 + 3000 = 5000. With the
// whole flight of 6000 the window would be 3000 + 3000 = 6000.
static void LimitedTransmitIsNotCountedInSsthresh(uint32 base) {
	TcpCongestion congestion;
	congestion.Reset(1000, base, false);

	uint32 unacknowledged = base + 1001U;
	VHAL_CHECK(!congestion.DuplicateAcknowledgment(unacknowledged, 4000U, base + 4001U));
	VHAL_CHECK_EQ(congestion.Window(), 5000U);
	VHAL_CHECK(!congestion.DuplicateAcknowledgment(unacknowledged, 5000U, base + 5001U));
	VHAL_CHECK_EQ(congestion.Window(), 6000U);
	VHAL_CHECK(congestion.DuplicateAcknowledgment(unacknowledged, 6000U, base + 6001U));
	VHAL_CHECK_EQ(congestion.Window(), 5000U);
}


// The window stops at 0xFFFF bytes, the largest it keeps. A peer without window scaling never offers more than 65535 bytes, so the limit holds
// no segment back. Worked with SMSS 1000: the initial window is 4000 bytes, and each acknowledgment in slow start adds 1000 bytes. After 20000
// acknowledgments the window would be 4000 + 20000000 = 20004000 bytes, which is above 0xFFFF = 65535, so it stops at the limit, and it never
// falls on the way.
static void SlowStartStopsAtTheWindowLimit() {
	TcpCongestion congestion;
	congestion.Reset(1000, 0U, false);

	uint32 previous = congestion.Window();
	for (uint32 index = 1U; index <= 20000U; index++) {
		congestion.NewDataAcknowledged(1000U, index * 1000U, 0U);
		VHAL_CHECK(congestion.Window() >= previous);
		previous = congestion.Window();
	}
	VHAL_CHECK_EQ(congestion.Window(), 0xFFFFU);
}


// The duplicates of a recovery inflate the window by one SMSS each (RFC 5681 section 3.2 step 4), and the limit holds there too. Worked with
// SMSS 1000: the entry with a flight of 4000 gives a window of 5000. Then 20000 more duplicates would give 5000 + 20000000 bytes, so the window
// stops at 0xFFFF and never falls.
static void DuplicatesInARecoveryStopAtTheWindowLimit(uint32 base) {
	TcpCongestion congestion;
	congestion.Reset(1000, base, false);

	uint32 unacknowledged = base + 1001U;
	VHAL_CHECK(!congestion.DuplicateAcknowledgment(unacknowledged, 4000U, base + 4001U));
	VHAL_CHECK(!congestion.DuplicateAcknowledgment(unacknowledged, 4000U, base + 4001U));
	VHAL_CHECK(congestion.DuplicateAcknowledgment(unacknowledged, 4000U, base + 4001U));
	VHAL_CHECK_EQ(congestion.Window(), 5000U);

	uint32 previous = congestion.Window();
	for (uint32 index = 0U; index < 20000U; index++) {
		VHAL_CHECK(!congestion.DuplicateAcknowledgment(unacknowledged, 4000U, base + 4001U));
		VHAL_CHECK(congestion.Window() >= previous);
		previous = congestion.Window();
	}
	VHAL_CHECK_EQ(congestion.Window(), 0xFFFFU);
}


// The window of a segment of 65535 bytes: the initial window of two segments would pass the cap, so Reset stops it at 0xFFFF. A change to a
// smaller size scales the window by the ratio of the sizes, 65535 * 1460 / 65535 = 1460, which is computed in 32 bits.
static void InitialWindowOfAHugeSegmentIsStoppedAtTheCap() {
	TcpCongestion congestion;
	congestion.Reset(65535, 0U, false);
	VHAL_CHECK_EQ(congestion.Window(), 0xFFFFU);
	congestion.SegmentSizeChanged(1460);
	VHAL_CHECK_EQ(congestion.Window(), 1460U);
}


// avoidanceBytes is zeroed when a recovery starts, so the bytes counted before a loss do not grow the window after it. Worked with SMSS 1000
// and the sequence numbers from base. The first recovery sets ssthresh 2000 and ends with a full ACK at window 2000. A 1500-byte ACK in
// congestion avoidance leaves avoidanceBytes at 1500, below the window. The second recovery starts from a duplicate ACK at base + 5501 with a
// flight of 2000, so its entry sets ssthresh 2000, the window 5000 and the zeroing of avoidanceBytes; its full ACK at base + 7501 ends at 2000.
// The next 500-byte ACK then counts 500, below the window, so the window stays 2000. Without the zeroing the count would be 1500 + 500 = 2000,
// the window would grow to 3000, and it would keep the bytes of the time before the loss.
static void AvoidanceBytesBeforeALossDoNotGrowTheWindowAfterIt(uint32 base) {
	TcpCongestion congestion;
	congestion.Reset(1000, base, false);

	uint32 unacknowledged = base + 1001U;
	VHAL_CHECK(!congestion.DuplicateAcknowledgment(unacknowledged, 4000U, base + 4001U));
	VHAL_CHECK(!congestion.DuplicateAcknowledgment(unacknowledged, 4000U, base + 4001U));
	VHAL_CHECK(congestion.DuplicateAcknowledgment(unacknowledged, 4000U, base + 4001U));
	congestion.NewDataAcknowledged(4000U, base + 4001U, 0U);
	VHAL_CHECK_EQ(congestion.Window(), 2000U);

	congestion.NewDataAcknowledged(1500U, base + 5501U, 0U);
	VHAL_CHECK_EQ(congestion.Window(), 2000U);

	unacknowledged = base + 5501U;
	VHAL_CHECK(!congestion.DuplicateAcknowledgment(unacknowledged, 2000U, base + 7501U));
	VHAL_CHECK(!congestion.DuplicateAcknowledgment(unacknowledged, 2000U, base + 7501U));
	VHAL_CHECK(congestion.DuplicateAcknowledgment(unacknowledged, 2000U, base + 7501U));
	VHAL_CHECK_EQ(congestion.Window(), 5000U);
	congestion.NewDataAcknowledged(2000U, base + 7501U, 0U);
	VHAL_CHECK_EQ(congestion.Window(), 2000U);

	congestion.NewDataAcknowledged(500U, base + 8001U, 0U);
	VHAL_CHECK_EQ(congestion.Window(), 2000U);
}


// One recovery with two partial acknowledgments and a full one, from the first duplicate to the exit. Worked by hand with SMSS 1000 and the
// segments at base + 1, + 1001, + 2001 and + 3001, all sent, so highestSent is base + 4001 and recover becomes base + 4000:
//   the first ACK of base + 1001 takes slow start: cwnd 4000 -> 5000
//   three duplicates of base + 1001 with a flight of 3000: ssthresh = max(1500, 2000) = 2000, cwnd = 2000 + 3000 = 5000
//   a fourth duplicate inflates by one SMSS: cwnd 6000
//   partial ACK base + 2001: deflate by 1000 and add back 1000: cwnd 6000
//   partial ACK base + 3001: the same, cwnd 6000
//   full ACK base + 4001 with a flight of 1000: cwnd = min(2000, max(1000, 1000) + 1000) = 2000, and the recovery ends.
static void RecoveryWithTwoPartialAcknowledgments(uint32 base) {
	TcpCongestion congestion;
	congestion.Reset(1000, base, false);
	congestion.NewDataAcknowledged(1000U, base + 1001U, 3000U);
	VHAL_CHECK_EQ(congestion.Window(), 5000U);

	uint32 unacknowledged = base + 1001U;
	VHAL_CHECK(!congestion.DuplicateAcknowledgment(unacknowledged, 3000U, base + 4001U));
	VHAL_CHECK_EQ(congestion.Window(), 6000U);
	VHAL_CHECK(!congestion.DuplicateAcknowledgment(unacknowledged, 3000U, base + 4001U));
	VHAL_CHECK_EQ(congestion.Window(), 7000U);
	VHAL_CHECK(congestion.DuplicateAcknowledgment(unacknowledged, 3000U, base + 4001U));
	VHAL_CHECK_EQ(congestion.Window(), 5000U);
	VHAL_CHECK(congestion.RetransmitRequested());
	congestion.RetransmitDone();
	VHAL_CHECK(!congestion.RetransmitRequested());

	VHAL_CHECK(!congestion.DuplicateAcknowledgment(unacknowledged, 3000U, base + 4001U));
	VHAL_CHECK_EQ(congestion.Window(), 6000U);

	congestion.NewDataAcknowledged(1000U, base + 2001U, 3000U);
	VHAL_CHECK_EQ(congestion.Window(), 6000U);
	VHAL_CHECK(congestion.RetransmitRequested());
	congestion.RetransmitDone();

	congestion.NewDataAcknowledged(1000U, base + 3001U, 2000U);
	VHAL_CHECK_EQ(congestion.Window(), 6000U);
	VHAL_CHECK(congestion.RetransmitRequested());
	congestion.RetransmitDone();

	congestion.NewDataAcknowledged(1000U, base + 4001U, 1000U);
	VHAL_CHECK_EQ(congestion.Window(), 2000U);
	VHAL_CHECK(!congestion.RetransmitRequested());
}


// A recovery that ends with a full ACK, and the retransmission that was due is no longer due. Worked by hand with SMSS 1000: the entry with a
// flight of 5000 gives ssthresh = max(2500, 2000) = 2500 and cwnd = 2500 + 3000 = 5500, with recover = base + 6000. The full ACK base + 6001
// with a flight of 0 gives min(2500, max(0, 1000) + 1000) = 2000 (RFC 6582 section 3.2 step 3, option 1).
static void RecoveryEndsWithAFullAcknowledgment(uint32 base) {
	TcpCongestion congestion;
	congestion.Reset(1000, base, false);
	congestion.NewDataAcknowledged(1000U, base + 1001U, 4000U);
	uint32 unacknowledged = base + 1001U;
	VHAL_CHECK(!congestion.DuplicateAcknowledgment(unacknowledged, 5000U, base + 6001U));
	VHAL_CHECK(!congestion.DuplicateAcknowledgment(unacknowledged, 5000U, base + 6001U));
	VHAL_CHECK(congestion.DuplicateAcknowledgment(unacknowledged, 5000U, base + 6001U));

	congestion.NewDataAcknowledged(5000U, base + 6001U, 0U);
	VHAL_CHECK_EQ(congestion.Window(), 2000U);
	VHAL_CHECK(!congestion.RetransmitRequested());
}


// A time-out in a recovery ends it (RFC 6582 section 3.2 step 4). ssthresh is taken from the flight of 3000 bytes at the time-out, which is
// max(1500, 2000) = 2000, the window is one segment, and recover is the highest byte sent. The duplicates after it do not start another
// recovery, since their ACK does not cover that recover.
static void TimeoutInsideRecoveryEndsIt(uint32 base) {
	TcpCongestion congestion;
	congestion.Reset(1000, base, false);
	congestion.NewDataAcknowledged(1000U, base + 1001U, 3000U);
	uint32 unacknowledged = base + 1001U;
	VHAL_CHECK(!congestion.DuplicateAcknowledgment(unacknowledged, 3000U, base + 4001U));
	VHAL_CHECK(!congestion.DuplicateAcknowledgment(unacknowledged, 3000U, base + 4001U));
	VHAL_CHECK(congestion.DuplicateAcknowledgment(unacknowledged, 3000U, base + 4001U));
	VHAL_CHECK(congestion.RetransmitRequested());

	congestion.Timeout(3000U, base + 4001U, true);
	VHAL_CHECK_EQ(congestion.Window(), 1000U);
	VHAL_CHECK(!congestion.RetransmitRequested());

	VHAL_CHECK(!congestion.DuplicateAcknowledgment(unacknowledged, 3000U, base + 4001U));
	VHAL_CHECK(!congestion.DuplicateAcknowledgment(unacknowledged, 3000U, base + 4001U));
	VHAL_CHECK(!congestion.DuplicateAcknowledgment(unacknowledged, 3000U, base + 4001U));
	VHAL_CHECK(!congestion.RetransmitRequested());
	VHAL_CHECK_EQ(congestion.Window(), 1000U);
}


// A repeated time-out for the same segment holds ssthresh (RFC 5681 section 3.1: equation 4 applies when the segment has not been resent by the
// timer). After the first time-out ssthresh is 2000. A second one with a flight of 8000 leaves it at 2000, so the second ACK takes the window
// to 2000 and not to 3000, which a threshold of 4000 would give.
static void RepeatedTimeoutHoldsSsthresh() {
	TcpCongestion congestion;
	congestion.Reset(1000, 0U, false);
	congestion.Timeout(1000U, 1000U, true);
	congestion.Timeout(8000U, 8000U, false);
	VHAL_CHECK_EQ(congestion.Window(), 1000U);

	congestion.NewDataAcknowledged(1000U, 1000U, 0U);
	VHAL_CHECK_EQ(congestion.Window(), 2000U);
	congestion.NewDataAcknowledged(1000U, 2000U, 0U);
	VHAL_CHECK_EQ(congestion.Window(), 2000U);
}


int main() {
	InitialWindowOfAHugeSegmentIsStoppedAtTheCap();
	InitialWindowFollowsRfc5681();
	SynLossLeavesOneSegment();
	SlowStartGrowsByAtMostOneSegmentPerAck();
	AvoidanceCountsBytesAfterSsthresh();
	SsthreshIsAtLeastTwoSegments();
	IdleRestartsFromTheInitialWindow();
	ASmallerSegmentSizeScalesTheWindow();
	ThreeDuplicatesOfTheFirstSegmentStartARecovery(5000U);
	ThreeDuplicatesOfTheFirstSegmentStartARecovery(0xFFFFFF00U);
	ThreeDuplicatesAfterATimeoutThatDoNotCoverRecoverStartNothing(5000U);
	ThreeDuplicatesAfterATimeoutThatDoNotCoverRecoverStartNothing(0xFFFFFF00U);
	LimitedTransmitIsNotCountedInSsthresh(5000U);
	LimitedTransmitIsNotCountedInSsthresh(0xFFFFFF00U);
	SlowStartStopsAtTheWindowLimit();
	DuplicatesInARecoveryStopAtTheWindowLimit(5000U);
	DuplicatesInARecoveryStopAtTheWindowLimit(0xFFFFFF00U);
	AvoidanceBytesBeforeALossDoNotGrowTheWindowAfterIt(5000U);
	AvoidanceBytesBeforeALossDoNotGrowTheWindowAfterIt(0xFFFFFF00U);
	RecoveryWithTwoPartialAcknowledgments(5000U);
	RecoveryWithTwoPartialAcknowledgments(0xFFFFFF00U);
	RecoveryEndsWithAFullAcknowledgment(5000U);
	RecoveryEndsWithAFullAcknowledgment(0xFFFFFF00U);
	TimeoutInsideRecoveryEndsIt(5000U);
	TimeoutInsideRecoveryEndsIt(0xFFFFFF00U);
	RepeatedTimeoutHoldsSsthresh();
	return VhalCheck::Finish("TestTcpCongestion");
}
