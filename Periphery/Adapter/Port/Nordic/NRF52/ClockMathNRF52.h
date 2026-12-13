#pragma once
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>


// Pure arithmetic of the nRF52840 timing peripherals (TIMER, RTC, WDT). It has no register access, so the host tests build it
// without the MDK. The adapters use it for the prescalers, the tick conversions and the 24-bit counter of the RTC.
namespace ClockMathNRF52 {


// The base clock of every TIMER instance on the nRF52840 is 16 MHz: nrf_timer.h NRF_TIMER_BASE_FREQUENCY_GET falls through to
// NRF_TIMER_BASE_FREQUENCY_16MHZ for this chip, and nrfx_timer.c TIMER_FREQUENCY_VALID_CHECK takes a clock of 16 MHz divided by a
// power of two.
inline constexpr uint32 timerBaseHz = 16000000U;

// The largest PRESCALER value of TIMER: nrf_timer.h NRF_TIMER_PRESCALER_MAX is 9, so the slowest clock is 31250 Hz.
inline constexpr uint32 timerPrescalerMax = 9U;

// The RTC prescaler is 12 bits: nrf52840_bitfields.h RTC_PRESCALER_PRESCALER_Msk. The counter divides its clock by PRESCALER + 1.
inline constexpr uint32 rtcPrescalerMax = 4095U;

// The RTC counter is 24 bits: nrf52840_bitfields.h RTC_COUNTER_COUNTER_Msk, and nrf_rtc.h NRF_RTC_COUNTER_MAX. It wraps to zero
// after 2^24 ticks, and EVENTS_OVRFLW is set then.
inline constexpr uint32 rtcCounterBits = 24U;
inline constexpr uint32 rtcCounterMask = 0xFFFFFFU;
inline constexpr uint64 rtcCounterSpan = 0x1000000ULL;


// The result of a prescaler selection: the register value, and the clock that the register gives. status is ok only when the
// selection holds. A refusal carries the status and no clock.
struct PrescalerChoice {
	ResultStatus status = ResultStatus::invalidParameter;
	uint32 prescaler = 0;
	uint32 clockHz = 0;
};


// The TIMER prescaler for the fastest clock at or below requestedHz. The clock is 16 MHz divided by 2^PRESCALER, PRESCALER 0 to 9.
// A requested clock of zero is invalidParameter, and one below 31250 Hz is outOfRange.
inline PrescalerChoice TimerPrescalerFor(uint32 requestedHz) {
	PrescalerChoice choice;
	if (requestedHz == 0U) {
		choice.status = ResultStatus::invalidParameter;
		return choice;
	}

	for (uint32 prescaler = 0; prescaler <= timerPrescalerMax; prescaler++) {
		uint32 clockHz = timerBaseHz >> prescaler;
		if (clockHz <= requestedHz) {
			choice.status = ResultStatus::ok;
			choice.prescaler = prescaler;
			choice.clockHz = clockHz;
			return choice;
		}
	}

	choice.status = ResultStatus::outOfRange;
	return choice;
}


// The RTC prescaler that divides clockHz to tickHz. The division must be exact and its divisor, PRESCALER + 1, must lie between 1 and
// 4096. A tickHz of zero, or one that does not divide clockHz, is invalidParameter. A divisor above 4096 is outOfRange.
inline PrescalerChoice RtcPrescalerFor(uint32 clockHz, uint32 tickHz) {
	PrescalerChoice choice;
	if (tickHz == 0U || clockHz == 0U || clockHz % tickHz != 0U || tickHz > clockHz) {
		choice.status = ResultStatus::invalidParameter;
		return choice;
	}

	uint32 divisor = clockHz / tickHz;
	if (divisor - 1U > rtcPrescalerMax) {
		choice.status = ResultStatus::outOfRange;
		return choice;
	}

	choice.status = ResultStatus::ok;
	choice.prescaler = divisor - 1U;
	choice.clockHz = tickHz;
	return choice;
}


// The number of ticks of clockHz that a span of milliseconds needs, rounded up, so the tick count is never short of the span.
inline uint64 MillisecondsToTicksCeil(uint32 milliseconds, uint32 clockHz) {
	return (static_cast<uint64>(milliseconds) * clockHz + 999ULL) / 1000ULL;
}


// The milliseconds of a tick count of clockHz, rounded up, so a deadline given in milliseconds is never shorter than the counter runs.
inline uint64 TicksToMillisecondsCeil(uint64 ticks, uint32 clockHz) {
	return (ticks * 1000ULL + clockHz - 1ULL) / clockHz;
}


// The full 64-bit count of RTC ticks, from the overflow count of the software, the 24-bit counter and whether an overflow is pending.
// Pending means EVENTS_OVRFLW is set and the interrupt has not yet counted it. The pending wrap is counted only when the counter is in
// its first half, the part after the wrap: a counter in its second half was read before the wrap, so the wrap is still ahead of it.
// The caller reads the counter first and the flag second, with the interrupts masked. A wrap between the two reads then leaves the flag
// set with a counter from before the wrap, which is the second half, so it is not counted twice. A wrap before the first read is
// counted through the flag.
inline uint64 CounterTicks(uint64 overflowCount, uint32 counter, bool overflowPending) {
	uint64 wraps = overflowCount;
	if (overflowPending && counter < (rtcCounterSpan / 2ULL)) {
		wraps++;
	}

	return wraps * rtcCounterSpan + (counter & rtcCounterMask);
}


}
