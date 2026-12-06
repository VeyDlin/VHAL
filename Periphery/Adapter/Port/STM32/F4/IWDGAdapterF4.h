#pragma once
#include <Adapter/IWDGAdapter.h>



using AIWDG = class IWDGAdapterF4;


// The independent watchdog of the STM32F4, clocked by its 32 kHz low-speed oscillator by default.
// The timeout is 4 x 2^PR x (RL + 1) / f (RM0008 section 19.4 and Table 96, the same peripheral on the F4 RM0090 section 20.4).
// SetParameters() takes the smallest prescaler whose table maximum reaches minDeadlineMs, then the smallest reload that reaches it.
// A minimum above the largest timeout (PR 6, RL 4095) is refused with invalidParameter and no register is written.
class IWDGAdapterF4: public IWDGAdapter<IWDG_TypeDef> {
private:
	// Register values: PR selects the divider 4 x 2^PR (0 to 6), RL is the reload value (0 to 4095).
	static constexpr uint32 maxPrescaler = 6;
	static constexpr uint32 maxReload = 4095;
	static constexpr uint32 baseDivider = 4;
	uint32 prescaler = 0;
	uint32 reloadCounter = 0;




public:
	IWDGAdapterF4() { }
	IWDGAdapterF4(IWDG_TypeDef *iwdg, uint32 busClockHz = 32000):IWDGAdapter(iwdg, busClockHz) { }





	virtual void Start() override {
		LL_IWDG_Enable(iwdgHandle);
		while(LL_IWDG_IsReady(iwdgHandle) != 1);
		Reset();
	}



	virtual void Reset() override {
		LL_IWDG_ReloadCounter(iwdgHandle);
	}



	// The IWDG cannot be stopped once it is started (RM0090 section 20.3), so this returns notSupported. It calls no hook and
	// leaves the state as it is, and the watchdog keeps running.
	virtual ResultStatus Deinitialization() override {
		return ResultStatus::notSupported;
	}



	// The timeout is rounded up to whole milliseconds so that it is never below the minimum that SetParameters() was given.
	virtual inline uint32 GetDeadlineMs() const override {
		uint64 ticks = (static_cast<uint64>(baseDivider) << prescaler) * (reloadCounter + 1);
		return static_cast<uint32>((ticks * 1000 + inputBusClockHz - 1) / inputBusClockHz);
	}





protected:
	virtual ResultStatus Initialization() override {
		auto status = BeforeInitialization();
		if(status != ResultStatus::ok) {
			return status;
		}

		status = CalculateDividers();
		if(status != ResultStatus::ok) {
			return status;
		}

		LL_IWDG_EnableWriteAccess(iwdgHandle);
		LL_IWDG_SetPrescaler(iwdgHandle, prescaler);
		LL_IWDG_SetReloadCounter(iwdgHandle, reloadCounter);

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

};
