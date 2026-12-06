#pragma once
#include <Adapter/IWDGAdapter.h>



using AIWDG = class IWDGAdapterG0;


class IWDGAdapterG0: public IWDGAdapter<IWDG_TypeDef> {
private:
	uint32 prescaler = LL_IWDG_PRESCALER_4;
	uint32 prescalerValue = 4;
	uint32 reloadCounter = 4095;




public:
	IWDGAdapterG0() { }
	IWDGAdapterG0(IWDG_TypeDef *iwdg, uint32 busClockHz = 32000):IWDGAdapter(iwdg, busClockHz) { }





	virtual void Start() override {
		LL_IWDG_Enable(iwdgHandle);
		while(LL_IWDG_IsReady(iwdgHandle) != 1);
		Reset();
	}


	virtual void Reset() override {
		LL_IWDG_ReloadCounter(iwdgHandle);
	}


	// The timeout is 4 x 2^PR x (RL + 1) / f. It is rounded up to whole milliseconds, so it is never below the time the counter runs.
	virtual inline uint32 GetDeadlineMs() const override {
		uint64 ticks = static_cast<uint64>(prescalerValue) * (reloadCounter + 1);
		return static_cast<uint32>((ticks * 1000 + inputBusClockHz - 1) / inputBusClockHz);
	}


	// The G0 watchdog cannot be stopped once it is started: the hardware keeps counting until a reset. The call therefore
	// returns notSupported, calls no hook and leaves the state as it was.
	virtual ResultStatus Deinitialization() override {
		return ResultStatus::notSupported;
	}






protected:
	virtual ResultStatus Initialization() override {
		auto status = BeforeInitialization();
		if(status != ResultStatus::ok) {
			return status;
		}

		LL_IWDG_EnableWriteAccess(iwdgHandle);
		LL_IWDG_SetPrescaler(iwdgHandle, prescaler);
		LL_IWDG_SetReloadCounter(iwdgHandle, reloadCounter);

		return AfterInitialization();
	}



	virtual ResultStatus CalculateDividers() override {

		return ResultStatus::ok;
	}

};















