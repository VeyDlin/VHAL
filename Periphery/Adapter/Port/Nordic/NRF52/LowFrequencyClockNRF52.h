#pragma once
#include <Adapter/Port/Nordic/Platform.h>
#include <System/System.h>
#include <Utilities/Result/ResultStatus.h>
#include <Utilities/Time/Ticks.h>
#include <nrf52/nrf52_erratas.h>


// The 32.768 kHz low-frequency clock (LFCLK) that the RTC and the watchdog count on. The clock belongs to the chip, not to one adapter:
// another user (a BLE stack, the BSP) may start it first, so this helper starts it only when nothing has started it, and never stops it.
//
// The rules, as nrfx_clock_lfclk.c applies them (nrfx_clock_lfclk_start, lines 223 to 282):
//   - a clock that is running keeps its source. The source is not changed, so the caller's clock is not stopped and restarted;
//   - a clock that a task has started but that is not yet running (LFCLKRUN.STATUS) is waited for, and its source is kept;
//   - otherwise the source is written to LFCLKSRC and the clock is started, then the start event is awaited.
//
// The start event is awaited for at most 1000 ms. An oscillator that does not start (a crystal the board does not have, for example)
// returns timeout, and the adapter that asked stays uninitialised.
//
// The sources. Rc is the internal 32.768 kHz RC oscillator, which needs no part and is accurate to the datasheet's ppm figure; Crystal is the
// external 32.768 kHz crystal (LFXO). The source is chosen by the adapter that starts the clock, so the caller that sets it is responsible
// for the board's crystal.
namespace LowFrequencyClockNRF52 {


// The frequency of the clock in both sources.
inline constexpr uint32 lowFrequencyHz = 32768U;

// The longest wait for the start event, in milliseconds.
inline constexpr uint32 startTimeoutMs = 1000U;

// The wait before the start task on chips where errata 132 applies (nrfx_clock_lfclk.c, lines 265 to 269). The check is dynamic, as nrfx
// makes it, and it is false on the nRF52840 in nrf52_erratas.h (nrf52_errata_132, its body has no 52840 branch).
inline constexpr uint32 errata132DelayUs = 138U;


enum class Source : uint32 {
	Rc,
	Crystal
};


// Makes the clock run with the given source, unless something already runs it. Returns ok when the clock runs, and timeout when it does
// not start in time.
inline ResultStatus EnsureRunning(Source source) {
	if ((NRF_CLOCK->LFCLKSTAT & CLOCK_LFCLKSTAT_STATE_Msk) != 0U) {
		return ResultStatus::ok;
	}

	uint32 startTick = System::GetTick32();
	if ((NRF_CLOCK->LFCLKRUN & CLOCK_LFCLKRUN_STATUS_Msk) == CLOCK_LFCLKRUN_STATUS_Triggered) {
		while ((NRF_CLOCK->LFCLKSTAT & CLOCK_LFCLKSTAT_STATE_Msk) == 0U) {
			if (Ticks::Exceeded(System::GetTick32(), startTick, startTimeoutMs)) {
				return ResultStatus::timeout;
			}
		}

		return ResultStatus::ok;
	}

	if (source == Source::Crystal) {
		NRF_CLOCK->LFCLKSRC = CLOCK_LFCLKSRC_SRC_Xtal;
	} else {
		NRF_CLOCK->LFCLKSRC = CLOCK_LFCLKSRC_SRC_RC;
	}

	if (nrf52_errata_132()) {
		System::DelayUs(errata132DelayUs);
	}

	NRF_CLOCK->EVENTS_LFCLKSTARTED = 0U;
	NRF_CLOCK->TASKS_LFCLKSTART = CLOCK_TASKS_LFCLKSTART_TASKS_LFCLKSTART_Trigger;

	while (NRF_CLOCK->EVENTS_LFCLKSTARTED == 0U) {
		if (Ticks::Exceeded(System::GetTick32(), startTick, startTimeoutMs)) {
			return ResultStatus::timeout;
		}
	}

	return ResultStatus::ok;
}


}
