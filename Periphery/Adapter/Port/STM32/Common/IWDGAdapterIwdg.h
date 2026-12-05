#pragma once
#include <Adapter/IWDGAdapter.h>



// Independent watchdog for the STM32 F1 and F4, which use the same IWDG register map and LL functions. A port's class derives from
// this one and gives the default bus clock of its low-speed oscillator. The prescaler and the reload value are fixed here.
class IWDGAdapterIwdg: public IWDGAdapter<IWDG_TypeDef> {
private:
	uint32 prescaler = LL_IWDG_PRESCALER_4;
	uint32 prescalerValue = 4;
	uint32 reloadCounter = 4095;




public:
	IWDGAdapterIwdg() { }
	IWDGAdapterIwdg(IWDG_TypeDef *iwdg, uint32 busClockHz):IWDGAdapter(iwdg, busClockHz) { }





	virtual void Start() override {
		LL_IWDG_Enable(iwdgHandle);
		while(LL_IWDG_IsReady(iwdgHandle) != 1);
		Reset();
	}



	virtual void Reset() override {
		LL_IWDG_ReloadCounter(iwdgHandle);
	}



	virtual inline constexpr uint32 GetDeadlineMs() const override {
		return 1000000 / (inputBusClockHz / prescalerValue / reloadCounter);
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
