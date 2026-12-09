#pragma once
#include <VHAL.h>


class BSP {
public:
	// The USB device's adapter: the OTG HS core at full speed. The device stack drives it, and the core's interrupt is the adapter's own.
	static AUSB usbAdapter;


public:
	// ESP-IDF sets up the clock and starts FreeRTOS before app_main(), so there is no InitSystem/InitClock here.
	static void Init() {
		InitSystemTick(1);
		System::Init();
	}


private:
	static void InitSystemTick(uint32 ms);
};
