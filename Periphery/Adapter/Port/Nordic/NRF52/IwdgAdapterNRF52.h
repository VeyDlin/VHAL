#pragma once
#include <Adapter/IwdgAdapter.h>
#include <Adapter/Port/Nordic/NRF52/ClockMathNRF52.h>
#include <Adapter/Port/Nordic/NRF52/LowFrequencyClockNRF52.h>


using AIwdg = class IwdgAdapterNRF52;


// The watchdog timer (WDT) of the nRF52840 as the IWDG part of IwdgAdapter. The WDT counts the low-frequency clock (32.768 kHz) down from
// its reload value CRV, and it resets the chip when the count reaches zero. The reset is the only way it stops.
//
// Once started, the WDT cannot be stopped. The nRF52840 WDT has one task, TASKS_START (nrf52840.h, NRF_WDT_Type, line 1959 onward), and no
// stop task. So Deinitialization() returns notSupported and changes nothing: the watchdog keeps counting, and the adapter stays in its state.
// Start() cannot be undone either. Start() is also the point of no return for the configuration: CONFIG, CRV and RREN are not changed
// once the WDT runs, so Initialization() returns busy for a SetParameters() that comes after Start().
//
// The deadline. Parameters::minDeadlineMs is converted to the counter's ticks, rounded up, so the reset comes no earlier than the deadline.
// CRV is 32 bits (nrf52840_bitfields.h WDT_CRV_CRV_Msk), so the largest deadline is about 37 hours at 32.768 kHz. GetDeadlineMs() gives the
// deadline the counter makes, in milliseconds, rounded up.
//
// Reload requests. A feed writes the reload value to RR[0] (Reset()), the magic 0x6E524635 of nrf52840_bitfields.h (WDT_RR_RR_Reload, line
// 19092). Only RR[0] is enabled, through RREN, so the feed is one register write. The other seven request registers are not used here, so one
// owner feeds the watchdog. The feed before the WDT is started does nothing, as the reset of the counter takes effect at the start.
//
// The debugger and sleep. CONFIG.HALT (WDT_CONFIG_HALT) decides whether the counter runs while the CPU is halted by the debugger. Pause, the
// default here, stops the counter during a halt, so a breakpoint does not reset the chip. CONFIG.SLEEP decides the same for sleep. Run, the
// default here, keeps the counter running in WFI, so a main loop that sleeps and stops feeding still resets the chip. Set these with
// SetPauseWhileHalted() and SetPauseWhileSleeping() before SetParameters(). They are written to CONFIG at the initialisation.
//
// The clock. The WDT needs the low-frequency clock. The adapter starts it with the source of SetClockSource(), the RC oscillator by default,
// and only when nothing else has started it (LowFrequencyClockNRF52::EnsureRunning). The clock is never stopped.
//
//   IwdgAdapterNRF52 iwdg(NRF_WDT);
class IwdgAdapterNRF52 : public IwdgAdapter<NRF_WDT_Type> {
public:
	// The clock source for the low-frequency clock, as the RTC adapter takes it.
	using ClockSource = LowFrequencyClockNRF52::Source;


private:
	// The value written to RR[0] to feed the watchdog.
	static constexpr uint32 reloadRequestValue = WDT_RR_RR_Reload;

	ClockSource clockSource = ClockSource::Rc;
	bool pauseWhileHalted = true;
	bool pauseWhileSleeping = false;
	uint32 reloadTicks = 0;


public:
	IwdgAdapterNRF52() = default;

	IwdgAdapterNRF52(NRF_WDT_Type* wdt, uint32 clockHz = LowFrequencyClockNRF52::lowFrequencyHz) : IwdgAdapter(wdt, clockHz) {
	}


	// The clock source that the start uses. A clock that is already running keeps its source.
	void SetClockSource(ClockSource value) {
		clockSource = value;
	}


	// True (the default) pauses the counter while the CPU is halted by the debugger. False keeps it counting.
	void SetPauseWhileHalted(bool value) {
		pauseWhileHalted = value;
	}


	// True pauses the counter while the CPU sleeps. False (the default) keeps it counting, so a sleep that never ends is reset.
	void SetPauseWhileSleeping(bool value) {
		pauseWhileSleeping = value;
	}


	// Starts the counter (TASKS_START) and feeds it. The start is not undone by any call. Nothing happens before SetParameters() succeeds.
	virtual void Start() override {
		if (peripheryState != PeripheryState::initialized) {
			return;
		}

		if ((iwdgHandle->RUNSTATUS & WDT_RUNSTATUS_RUNSTATUS_Msk) == 0U) {
			iwdgHandle->TASKS_START = WDT_TASKS_START_TASKS_START_Trigger;
		}

		Reset();
	}


	// Feeds the watchdog: the reload value is written to RR[0]. Nothing happens before SetParameters() succeeds.
	virtual void Reset() override {
		if (peripheryState != PeripheryState::initialized) {
			return;
		}

		iwdgHandle->RR[0] = reloadRequestValue;
	}


	// The nRF52840 WDT has no stop task. The call returns notSupported in every state and changes nothing: a started watchdog runs until the
	// reset, and a watchdog that is not started is not turned off by this port either, so the state is kept as the port found it.
	virtual ResultStatus Deinitialization() override {
		return ResultStatus::notSupported;
	}


	// The deadline the counter makes, in milliseconds, rounded up from the reload value.
	virtual inline uint32 GetDeadlineMs() const override {
		return static_cast<uint32>(ClockMathNRF52::TicksToMillisecondsCeil(reloadTicks, inputBusClockHz));
	}


protected:
	// The reload value, the RREN of RR[0] only, and the CONFIG of the halt and sleep behaviour. Busy when the watchdog already runs. The
	// clock is started first, and the watchdog needs it to count.
	virtual ResultStatus Initialization() override {
		if (parameters.minDeadlineMs == 0U) {
			return ResultStatus::invalidParameter;
		}

		if ((iwdgHandle->RUNSTATUS & WDT_RUNSTATUS_RUNSTATUS_Msk) != 0U) {
			return ResultStatus::busy;
		}

		uint64 ticks = ClockMathNRF52::MillisecondsToTicksCeil(parameters.minDeadlineMs, inputBusClockHz);
		if (ticks > 0xFFFFFFFFULL) {
			return ResultStatus::outOfRange;
		}

		ResultStatus status = BeforeInitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		status = LowFrequencyClockNRF52::EnsureRunning(clockSource);
		if (status != ResultStatus::ok) {
			return status;
		}

		uint32 haltField = pauseWhileHalted ? WDT_CONFIG_HALT_Pause : WDT_CONFIG_HALT_Run;
		uint32 sleepField = pauseWhileSleeping ? WDT_CONFIG_SLEEP_Pause : WDT_CONFIG_SLEEP_Run;
		iwdgHandle->CONFIG = (haltField << WDT_CONFIG_HALT_Pos) | (sleepField << WDT_CONFIG_SLEEP_Pos);
		iwdgHandle->CRV = static_cast<uint32>(ticks);
		iwdgHandle->RREN = WDT_RREN_RR0_Enabled;

		reloadTicks = static_cast<uint32>(ticks);
		return AfterInitialization();
	}


	// The reload is set by CRV, so there is no divider to compute. The clock of the counter is the low-frequency clock.
	virtual ResultStatus CalculateDividers() override {
		return ResultStatus::ok;
	}
};
