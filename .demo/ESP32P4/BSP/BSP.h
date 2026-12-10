#pragma once
#include <VHAL.h>
#include <Adapter/Port/ESP32/Common/USBDeviceAdapterBufferDmaESP.h>


class BSP {
public:
	// The USB device's adapter: the OTG HS core in buffer DMA mode, so the core moves the packets and the CPU does not write the FIFOs.
	// The device stack drives it, and the core's interrupt is the adapter's own.
	static AUSBBufferDma usbAdapter;


public:
	// ESP-IDF sets up the clock and starts FreeRTOS before app_main(), so there is no InitSystem/InitClock here.
	static void Init() {
		InitSystemTick(1);
		System::Init();
	}


private:
	static void InitSystemTick(uint32 ms);
};
