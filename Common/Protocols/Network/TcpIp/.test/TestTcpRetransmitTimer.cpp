#include <VhalCheck.h>
#include <Protocols/Network/TcpIp/TcpRetransmitTimer.h>
#include <Utilities/DataTypes.h>


// The retransmission timeout of RFC 6298, in whole milliseconds. The values are worked out by hand in each comment: SRTT and RTTVAR are
// the RFC's real numbers, and the timeout is the integer part of SRTT + 4 * RTTVAR, as the RFC's G of one millisecond gives it.
using TcpIp::TcpRetransmitTimer;


// Reset starts the RTO at one second (2.1).
static void StartsAtOneSecond() {
	TcpRetransmitTimer timer;
	timer.Reset(200);
	VHAL_CHECK_EQ(timer.TimeoutMs(), 1000U);
}


// A minimum above one second is the initial value: the RTO never starts below its floor (2.4).
static void StartsAtTheMinimumWhenItIsAboveOneSecond() {
	TcpRetransmitTimer timer;
	timer.Reset(1500);
	VHAL_CHECK_EQ(timer.TimeoutMs(), 1500U);
}


// The first sample R = 100 ms gives SRTT = 100 and RTTVAR = 50 (2.2), so RTO = 100 + 4 * 50 = 300 ms. The minimum of 200 ms does not change it.
static void FirstSampleSetsSrttAndVariation() {
	TcpRetransmitTimer timer;
	timer.Reset(200);
	timer.Sample(100);
	VHAL_CHECK_EQ(timer.TimeoutMs(), 300U);
}


// The second sample R' = 200 ms after the first one (2.3). With SRTT = 100 and RTTVAR = 50:
//   |SRTT - R'| = 100
//   RTTVAR = 0.75 * 50 + 0.25 * 100 = 62.5
//   SRTT = 0.875 * 100 + 0.125 * 200 = 112.5
//   RTO = 112.5 + 4 * 62.5 = 362.5, which is 362 in whole milliseconds.
static void SecondSampleFollowsTheRfcFormulas() {
	TcpRetransmitTimer timer;
	timer.Reset(200);
	timer.Sample(100);
	timer.Sample(200);
	VHAL_CHECK_EQ(timer.TimeoutMs(), 362U);
}


// A computed RTO below the minimum is raised to it (2.4): 300 ms becomes 1000 ms with a minimum of one second.
static void RaisesTheTimeoutToTheMinimum() {
	TcpRetransmitTimer timer;
	timer.Reset(1000);
	timer.Sample(100);
	VHAL_CHECK_EQ(timer.TimeoutMs(), 1000U);
}


// A computed RTO above the maximum of 60 seconds (2.5) is held at 60 seconds. R = 100000 ms gives SRTT + 4 * RTTVAR = 300000 ms.
static void CapsTheTimeoutAtTheMaximum() {
	TcpRetransmitTimer timer;
	timer.Reset(200);
	timer.Sample(100000);
	VHAL_CHECK_EQ(timer.TimeoutMs(), TcpRetransmitTimer::maximumMs);
}


// Each back-off doubles the RTO (5.5), from one second to 60 seconds, and the doubling stops at the maximum.
static void BackOffDoublesUpToTheMaximum() {
	TcpRetransmitTimer timer;
	timer.Reset(1000);

	timer.BackOff();
	VHAL_CHECK_EQ(timer.TimeoutMs(), 2000U);
	timer.BackOff();
	VHAL_CHECK_EQ(timer.TimeoutMs(), 4000U);
	timer.BackOff();
	VHAL_CHECK_EQ(timer.TimeoutMs(), 8000U);
	timer.BackOff();
	VHAL_CHECK_EQ(timer.TimeoutMs(), 16000U);
	timer.BackOff();
	VHAL_CHECK_EQ(timer.TimeoutMs(), 32000U);
	timer.BackOff();
	VHAL_CHECK_EQ(timer.TimeoutMs(), 60000U);
	timer.BackOff();
	VHAL_CHECK_EQ(timer.TimeoutMs(), 60000U);
}


// A sample ends the back-off: the RTO is computed again from SRTT and RTTVAR (5.6 and 2.3). After the first sample the RTO is 300 ms, the
// back-off makes it 600 ms, and the next sample R = 100 ms gives |SRTT - R| = 0, so RTTVAR = 0.75 * 50 = 37.5, SRTT stays 100, and the
// RTO is 100 + 4 * 37.5 = 250 ms, not 600.
static void ASampleEndsTheBackOff() {
	TcpRetransmitTimer timer;
	timer.Reset(200);
	timer.Sample(100);
	timer.BackOff();
	VHAL_CHECK_EQ(timer.TimeoutMs(), 600U);
	timer.Sample(100);
	VHAL_CHECK_EQ(timer.TimeoutMs(), 250U);
}


// A sample of zero milliseconds gives SRTT = 0 and RTTVAR = 0, and the variance term is G, which is one millisecond (2.3, 4). The RTO of
// one millisecond is raised to the minimum.
static void ASampleOfZeroUsesTheClockGranularity() {
	TcpRetransmitTimer timer;
	timer.Reset(1);
	timer.Sample(0);
	VHAL_CHECK_EQ(timer.TimeoutMs(), 1U);

	TcpRetransmitTimer floored;
	floored.Reset(200);
	floored.Sample(0);
	VHAL_CHECK_EQ(floored.TimeoutMs(), 200U);
}


// The timeout of a SYN that was not answered is three seconds or more when data starts (5.7): an RTO of one second becomes three seconds,
// and an RTO that is already above three seconds stays as it is.
static void HandshakeRaisesASmallTimeoutToThreeSeconds() {
	TcpRetransmitTimer timer;
	timer.Reset(200);
	timer.HandshakeAfterTimeout();
	VHAL_CHECK_EQ(timer.TimeoutMs(), TcpRetransmitTimer::afterSynTimeoutMs);
}


// After three back-offs the RTO is 8 seconds, above the 3 seconds of 5.7, so the handshake rule leaves it alone.
static void HandshakeKeepsALargerTimeout() {
	TcpRetransmitTimer timer;
	timer.Reset(200);
	timer.BackOff();
	timer.BackOff();
	timer.BackOff();
	VHAL_CHECK_EQ(timer.TimeoutMs(), 8000U);
	timer.HandshakeAfterTimeout();
	VHAL_CHECK_EQ(timer.TimeoutMs(), 8000U);
}


// Reset discards the samples and the back-off: the timer starts again at one second, and the next sample is the first one (2.2).
static void ResetStartsAgainFromTheFirstSample() {
	TcpRetransmitTimer timer;
	timer.Reset(200);
	timer.Sample(100);
	timer.Sample(200);
	timer.BackOff();
	timer.Reset(200);
	VHAL_CHECK_EQ(timer.TimeoutMs(), 1000U);
	timer.Sample(100);
	VHAL_CHECK_EQ(timer.TimeoutMs(), 300U);
}


int main() {
	StartsAtOneSecond();
	StartsAtTheMinimumWhenItIsAboveOneSecond();
	FirstSampleSetsSrttAndVariation();
	SecondSampleFollowsTheRfcFormulas();
	RaisesTheTimeoutToTheMinimum();
	CapsTheTimeoutAtTheMaximum();
	BackOffDoublesUpToTheMaximum();
	ASampleEndsTheBackOff();
	ASampleOfZeroUsesTheClockGranularity();
	HandshakeRaisesASmallTimeoutToThreeSeconds();
	HandshakeKeepsALargerTimeout();
	ResetStartsAgainFromTheFirstSample();
	return VhalCheck::Finish("TestTcpRetransmitTimer");
}
