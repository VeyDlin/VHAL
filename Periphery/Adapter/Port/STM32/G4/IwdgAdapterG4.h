#pragma once
#include <Adapter/IwdgAdapter.h>
#include <Utilities/Time/WaitFor.h>



using AIwdg = class IwdgAdapterG4;


// The independent watchdog of the STM32G4, clocked by its 32 kHz low-speed oscillator by default.
// The timeout is 4 x 2^PR x (RL + 1) / f, where f is the busClockHz given to the constructor. The same formula as the F4 port
// (IwdgAdapterF4.h), for the same peripheral.
// SetParameters() takes the smallest prescaler whose largest timeout reaches minDeadlineMs, then the smallest reload that reaches it.
// A minimum above the largest timeout (PR 6, RL 4095: 32768 ms at 32 kHz) is refused with invalidParameter, and so is a clock of zero.
// A refused call writes no register and no key.
// Before Start() the object writes no register: SetParameters() only sets the deadline that Start() will apply. A watchdog that was
// started by the option bytes is not known to the object until Start() is called.
// Start() writes the start key first, then waits for the update flags, writes the write-access key, the prescaler and the reload value,
// waits for the update flags again and reloads the counter. The writes follow ST's HAL_IWDG_Init: the start key, the write-access key,
// PR and RLR, then the wait (Src/stm32g4xx_hal_iwdg.c, lines 188 to 225 of the local copy in the ST stm32g4xx-hal-driver repository,
// https://github.com/STMicroelectronics/stm32g4xx-hal-driver/blob/master/Src/stm32g4xx_hal_iwdg.c). The HAL waits only after the
// writes; the wait before them is added by this port. On a running watchdog SetParameters() writes the new timing in the same way and
// then reloads the counter, so the new deadline runs from that call.
// Each wait for the update flags is bounded by the HAL's own default timeout. A flag that stays set after the bound is reported as
// timeout by SetParameters(). Start() has no result to report, so it does not show such a flag; it writes the timing and reloads the
// counter in both cases.
// Deinitialization() returns notSupported: the watchdog cannot be stopped once it runs.
class IwdgAdapterG4: public IwdgAdapter<IWDG_TypeDef> {
private:
	// Register values: PR selects the divider 4 x 2^PR (0 to 6), RL is the reload value (0 to 4095).
	static constexpr uint32 maxPrescaler = 6U;
	static constexpr uint32 maxReload = 4095U;
	static constexpr uint32 baseDivider = 4U;

	// The bound of each wait for the update flags: the HAL_IWDG_DEFAULT_TIMEOUT of the G4 HAL (Src/stm32g4xx_hal_iwdg.c lines 129 to 130).
	// It is 6 x 256 x 1000 / (LSI_VALUE / 128) + (LSI_STARTUP_TIME / 1000 + 1) ms, which is 6144 + 1 = 6145 ms at LSI_VALUE 32000 Hz
	// (stm32g4xx_ll_rcc.h line 124) and LSI_STARTUP_TIME 130 us (stm32g431xx.h line 1197). A wait ends as soon as the flags clear, so the
	// bound costs time only when a flag never clears. A smaller bound would time out on a slow LSI where the HAL waits.
	static constexpr uint32 updateTimeoutMs = 6145U;

	uint32 prescaler = 0U;
	uint32 reloadCounter = 4095U;
	bool started = false;




public:
	IwdgAdapterG4() { }
	IwdgAdapterG4(IWDG_TypeDef *iwdg, uint32 busClockHz = 32000):IwdgAdapter(iwdg, busClockHz) { }





	virtual void Start() override {
		LL_IWDG_Enable(iwdgHandle);
		started = true;
		ApplyTiming();
	}


	virtual void Reset() override {
		LL_IWDG_ReloadCounter(iwdgHandle);
	}


	// The G4 watchdog cannot be stopped once Start() has run: the hardware keeps counting until a reset. So this port never
	// turns it off, runs no hook and keeps the state.
	virtual ResultStatus Deinitialization() override {
		return ResultStatus::notSupported;
	}


	// The timeout is rounded up to whole milliseconds so that it is never below the minimum that SetParameters() was given.
	// A clock of zero has no timeout, so the call returns 0.
	virtual inline uint32 GetDeadlineMs() const override {
		if(inputBusClockHz == 0) {
			return 0U;
		}

		uint64 ticks = (static_cast<uint64>(baseDivider) << prescaler) * (reloadCounter + 1);
		return static_cast<uint32>((ticks * 1000 + inputBusClockHz - 1) / inputBusClockHz);
	}






protected:
	virtual ResultStatus Initialization() override {
		ResultStatus status = BeforeInitialization();
		if(status != ResultStatus::ok) {
			return status;
		}

		status = CalculateDividers();
		if(status != ResultStatus::ok) {
			return status;
		}

		if(started && !ApplyTiming()) {
			return ResultStatus::timeout;
		}

		return AfterInitialization();
	}



	virtual ResultStatus CalculateDividers() override {
		if(inputBusClockHz == 0) {
			return ResultStatus::invalidParameter;
		}

		uint64 minimumMs = parameters.minDeadlineMs;
		uint64 clock = inputBusClockHz;

		for(uint32 candidate = 0; candidate <= maxPrescaler; candidate++) {
			uint64 divider = static_cast<uint64>(baseDivider) << candidate;
			uint64 maximumMs = divider * (maxReload + 1) * 1000 / clock;
			if(minimumMs > maximumMs) {
				continue;
			}

			uint64 stepMs1000 = divider * 1000;
			uint64 steps = (minimumMs * clock + stepMs1000 - 1) / stepMs1000;
			if(steps == 0) {
				steps = 1;
			}

			prescaler = candidate;
			reloadCounter = static_cast<uint32>(steps - 1);
			return ResultStatus::ok;
		}

		return ResultStatus::invalidParameter;
	}



private:
	// Writes the timing in ST's order and reloads the counter. The wait before the writes and the wait after them are each bounded by
	// updateTimeoutMs. The writes and the reload run in every case, so a flag that does not clear does not leave the counter unreloaded.
	// Returns true when both waits saw the flags clear.
	bool ApplyTiming() {
		bool clearedBefore = WaitFor([this]() -> bool {
			return LL_IWDG_IsReady(iwdgHandle) == 1U;
		}, updateTimeoutMs);

		LL_IWDG_EnableWriteAccess(iwdgHandle);
		LL_IWDG_SetPrescaler(iwdgHandle, prescaler);
		LL_IWDG_SetReloadCounter(iwdgHandle, reloadCounter);

		bool clearedAfter = WaitFor([this]() -> bool {
			return LL_IWDG_IsReady(iwdgHandle) == 1U;
		}, updateTimeoutMs);

		LL_IWDG_ReloadCounter(iwdgHandle);
		return clearedBefore && clearedAfter;
	}

};
