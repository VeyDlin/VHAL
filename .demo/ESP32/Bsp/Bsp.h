#pragma once
#include <VHAL.h>


class Bsp {
public:
	static AUart consoleSerial;
	static AIwdg mcuWatchDog;
	static AGpio ledPin;


public:
	// ESP-IDF sets up the clock and starts FreeRTOS before app_main(), so there is no InitSystem/InitClock here.
	static void Init() {
		InitSystemTick(1);
		System::Init();

		InitIO();
	}


private:
	static void InitSystemTick(uint32 ms);
	static void InitIO();
};
