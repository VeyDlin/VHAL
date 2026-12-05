#pragma once
#include <Adapter/Port/STM32/Common/IWDGAdapterIwdg.h>



using AIWDG = class IWDGAdapterF4;


// The independent watchdog of the STM32F4, clocked by its 32 kHz low-speed oscillator.
class IWDGAdapterF4: public IWDGAdapterIwdg {
public:
	IWDGAdapterF4() { }
	IWDGAdapterF4(IWDG_TypeDef *iwdg, uint32 busClockHz = 32000):IWDGAdapterIwdg(iwdg, busClockHz) { }
};
