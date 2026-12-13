#include <Adapter/Port/Nordic/NRF52/ClockMathNRF52.h>
#include <VhalCheck.h>


// Host tests of the nRF52 clock arithmetic: the TIMER and RTC prescalers, the tick conversions and the 24-bit counter of the RTC.
// The expected values are worked out by hand from the register widths named in ClockMathNRF52.h.


using namespace ClockMathNRF52;


int main() {
	// TIMER: 16 MHz divided by 2^PRESCALER, the fastest clock at or below the request.
	PrescalerChoice timerFull = TimerPrescalerFor(16000000U);
	VHAL_CHECK_EQ(timerFull.status, ResultStatus::ok);
	VHAL_CHECK_EQ(timerFull.prescaler, 0U);
	VHAL_CHECK_EQ(timerFull.clockHz, 16000000U);

	PrescalerChoice timerAbove = TimerPrescalerFor(100000000U);
	VHAL_CHECK_EQ(timerAbove.status, ResultStatus::ok);
	VHAL_CHECK_EQ(timerAbove.prescaler, 0U);

	PrescalerChoice timerHalf = TimerPrescalerFor(8000000U);
	VHAL_CHECK_EQ(timerHalf.status, ResultStatus::ok);
	VHAL_CHECK_EQ(timerHalf.prescaler, 1U);
	VHAL_CHECK_EQ(timerHalf.clockHz, 8000000U);

	PrescalerChoice timerJustBelow = TimerPrescalerFor(7999999U);
	VHAL_CHECK_EQ(timerJustBelow.status, ResultStatus::ok);
	VHAL_CHECK_EQ(timerJustBelow.prescaler, 2U);
	VHAL_CHECK_EQ(timerJustBelow.clockHz, 4000000U);

	PrescalerChoice timerSlowest = TimerPrescalerFor(31250U);
	VHAL_CHECK_EQ(timerSlowest.status, ResultStatus::ok);
	VHAL_CHECK_EQ(timerSlowest.prescaler, 9U);
	VHAL_CHECK_EQ(timerSlowest.clockHz, 31250U);

	PrescalerChoice timerTooSlow = TimerPrescalerFor(31249U);
	VHAL_CHECK_EQ(timerTooSlow.status, ResultStatus::outOfRange);

	PrescalerChoice timerZero = TimerPrescalerFor(0U);
	VHAL_CHECK_EQ(timerZero.status, ResultStatus::invalidParameter);

	// RTC: the prescaler divides the 32.768 kHz clock to the tick, and PRESCALER is the divisor minus one.
	PrescalerChoice rtcUnity = RtcPrescalerFor(32768U, 32768U);
	VHAL_CHECK_EQ(rtcUnity.status, ResultStatus::ok);
	VHAL_CHECK_EQ(rtcUnity.prescaler, 0U);

	PrescalerChoice rtcOneKilohertz = RtcPrescalerFor(32768U, 1024U);
	VHAL_CHECK_EQ(rtcOneKilohertz.status, ResultStatus::ok);
	VHAL_CHECK_EQ(rtcOneKilohertz.prescaler, 31U);

	PrescalerChoice rtcLargest = RtcPrescalerFor(32768U, 8U);
	VHAL_CHECK_EQ(rtcLargest.status, ResultStatus::ok);
	VHAL_CHECK_EQ(rtcLargest.prescaler, 4095U);

	PrescalerChoice rtcDivisorTooLarge = RtcPrescalerFor(32768U, 4U);
	VHAL_CHECK_EQ(rtcDivisorTooLarge.status, ResultStatus::outOfRange);

	PrescalerChoice rtcNotDividing = RtcPrescalerFor(32768U, 3000U);
	VHAL_CHECK_EQ(rtcNotDividing.status, ResultStatus::invalidParameter);

	PrescalerChoice rtcZeroTick = RtcPrescalerFor(32768U, 0U);
	VHAL_CHECK_EQ(rtcZeroTick.status, ResultStatus::invalidParameter);

	PrescalerChoice rtcTickAboveClock = RtcPrescalerFor(32768U, 65536U);
	VHAL_CHECK_EQ(rtcTickAboveClock.status, ResultStatus::invalidParameter);

	// Milliseconds and ticks, rounded so that a deadline is never shorter than the counter runs.
	VHAL_CHECK_EQ(MillisecondsToTicksCeil(1000U, 32768U), 32768ULL);
	VHAL_CHECK_EQ(MillisecondsToTicksCeil(1U, 32768U), 33ULL);
	VHAL_CHECK_EQ(MillisecondsToTicksCeil(3U, 32768U), 99ULL);
	VHAL_CHECK_EQ(MillisecondsToTicksCeil(0U, 32768U), 0ULL);

	VHAL_CHECK_EQ(TicksToMillisecondsCeil(32768ULL, 32768U), 1000ULL);
	VHAL_CHECK_EQ(TicksToMillisecondsCeil(1ULL, 32768U), 1ULL);
	VHAL_CHECK_EQ(TicksToMillisecondsCeil(32769ULL, 32768U), 1001ULL);

	// The 24-bit counter. An overflow pending in the first half of the counter is one wrap that the interrupt has not counted yet.
	VHAL_CHECK_EQ(rtcCounterSpan, 16777216ULL);
	VHAL_CHECK_EQ(CounterTicks(0U, 0x000010U, false), 16ULL);
	VHAL_CHECK_EQ(CounterTicks(0U, 0xFFFFF0U, false), 16777200ULL);
	VHAL_CHECK_EQ(CounterTicks(0U, 0x000010U, true), 16777232ULL);
	VHAL_CHECK_EQ(CounterTicks(5U, 0xFFFFF0U, true), 5ULL * 16777216ULL + 16777200ULL);
	VHAL_CHECK_EQ(CounterTicks(5U, 0x000010U, false), 5ULL * 16777216ULL + 16ULL);
	VHAL_CHECK_EQ(CounterTicks(5U, 0x1000010U, false), 5ULL * 16777216ULL + 16ULL);

	return VhalCheck::Finish("TestClockMathNRF52");
}
