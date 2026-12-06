#pragma once
#include <Adapter/IWDGAdapter.h>



using AIWDG = class IWDGAdapterG4;


class IWDGAdapterG4: public IWDGAdapter<IWDG_TypeDef> {
private:
	uint32 prescaler = LL_IWDG_PRESCALER_4;
	uint32 prescalerValue = 4;
	uint32 reloadCounter = 4095;




public:
	IWDGAdapterG4() { }
	IWDGAdapterG4(IWDG_TypeDef *iwdg, uint32 busClockHz = 32000):IWDGAdapter(iwdg, busClockHz) { }





	virtual void Start() override {
		LL_IWDG_Enable(iwdgHandle);
		while(LL_IWDG_IsReady(iwdgHandle) != 1);
		Reset();
	}


	virtual void Reset() override {
		LL_IWDG_ReloadCounter(iwdgHandle);
	}


	// The G4 watchdog cannot be stopped once Start() has run: the hardware keeps counting until a reset. So this port never
	// turns it off, runs no hook and keeps the state.
	virtual ResultStatus Deinitialization() override {
		return ResultStatus::notSupported;
	}


	// The timeout is 4 x 2^PR x (RL + 1) / f. It is rounded up to whole milliseconds, so it is never below the time the counter runs.
	virtual inline uint32 GetDeadlineMs() const override {
		uint64 ticks = static_cast<uint64>(prescalerValue) * (reloadCounter + 1);
		return static_cast<uint32>((ticks * 1000 + inputBusClockHz - 1) / inputBusClockHz);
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
		// TODO: [VHAL] [IWDG] [G4] [ADD SUPPORT]
		return ResultStatus::ok;
	}

};















