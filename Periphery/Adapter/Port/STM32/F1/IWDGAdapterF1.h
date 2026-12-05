#pragma once
#include <Adapter/Port/STM32/Common/IWDGAdapterIwdg.h>



using AIWDG = class IWDGAdapterF1;


// The independent watchdog of the STM32F1, clocked by its 40 kHz low-speed oscillator (RM0008, section 6 and section 19).
class IWDGAdapterF1: public IWDGAdapterIwdg {
public:
	IWDGAdapterF1() { }
	IWDGAdapterF1(IWDG_TypeDef *iwdg, uint32 busClockHz = 40000):IWDGAdapterIwdg(iwdg, busClockHz) { }
};
