#pragma once
#include <VHAL.h>
#include <Adapter/Port/Nordic/NRF52/GPIOAdapterNRF52.h>
#include <Adapter/Port/Nordic/NRF52/SPIAdapterNRF52.h>
#if defined(VHAL_BENCH_USB)
	#include <Adapter/Port/Nordic/NRF52/USBDeviceAdapterNRF52.h>
#endif


// Board support of the nRF52840 demo: the clock and the 1 ms tick (the port's System::Init), the external rail, the SPI NOR flash, and
// the USB device controller of the USB bench.
//
// The wiring of the flash and the rail, as pin numbers (port * 32 + pin):
//   flash chip select   P0.02 (2)
//   flash SCK           P1.15 (47)
//   flash MISO          P1.13 (45)
//   flash MOSI          P1.11 (43)
//   rail enable         P0.13 (13), an output driven high at start: it switches the external 3.3 V rail of a module that has one.
//
// The flash is on SPIM3. The console is RTT (DemoNor), so no UART pin is used. The USB device uses the USBD peripheral and the POWER
// events of the supply; its pins are the USB connector's, so the BSP sets no pin for it. The USB parts exist only in the USB bench
// (VHAL_BENCH_USB), so the NOR test image does not contain them.
class BSP {
public:
	// The flash chip select, the flash bus and the rail enable. The bus takes the chip select as its Parameters::chipSelectPin.
	static GPIOAdapterNRF52 flashChipSelect;
	static SPIAdapterNRF52 flashSpi;
	static GPIOAdapterNRF52 railEnable;
#if defined(VHAL_BENCH_USB)
	// The USB device controller. The USB bench sets its events through its device core; InitUsb() starts it.
	static AUSB usbAdapter;
#endif


public:
	// Starts the clock and the tick, and drives the rail high. The rail is given time to settle before the caller uses the flash.
	static ResultStatus Init();

#if defined(VHAL_BENCH_USB)
	// Enables the USBD and POWER interrupt lines and starts the USB adapter with the endpoint numbers the bench uses. Called after Init(),
	// before the USB device starts.
	static ResultStatus InitUsb();
#endif
};
