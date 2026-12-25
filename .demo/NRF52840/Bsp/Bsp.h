#pragma once
#include <VHAL.h>
#if !defined(VHAL_USB_NETWORK)
	#include <Adapter/Port/Nordic/NRF52/GpioAdapterNRF52.h>
	#include <Adapter/Port/Nordic/NRF52/SpiAdapterNRF52.h>
#endif
#if defined(VHAL_BENCH_USB) || defined(VHAL_RING_STORE_DOWNLOAD) || defined(VHAL_USB_NETWORK)
	#include <Adapter/Port/Nordic/NRF52/UsbDeviceAdapterNRF52.h>
#endif


// Board support of the nRF52840 demo: the clock and the 1 ms tick (the port's System::Init), the external rail, the SPI NOR flash, and
// the USB device controller of the USB demos.
//
// The wiring of the flash and the rail, as pin numbers (port * 32 + pin):
//   flash chip select   P0.02 (2)
//   flash SCK           P1.15 (47)
//   flash MISO          P1.13 (45)
//   flash MOSI          P1.11 (43)
//   rail enable         P0.13 (13), an output driven high at start: it switches the external 3.3 V rail of a module that has one.
//
// The flash is on SPIM3. The console is RTT (DemoNor), so no UART pin is used. The USB device uses the USBD peripheral and the POWER
// events of the supply; its pins are the USB connector's, so the BSP sets no pin for it. The USB parts exist only in the USB demos
// (VHAL_BENCH_USB, VHAL_RING_STORE_DOWNLOAD and VHAL_USB_NETWORK), so the NOR test image does not contain them.
//
// The network image (VHAL_USB_NETWORK) uses no flash and no rail: its flash and rail objects are not built, so the image has no SPI
// driver and drives no pin but the USB connector's.
class Bsp {
public:
#if !defined(VHAL_USB_NETWORK)
	// The flash chip select, the flash bus and the rail enable. The bus takes the chip select as its Parameters::chipSelectPin.
	static GpioAdapterNRF52 flashChipSelect;
	static SpiAdapterNRF52 flashSpi;
	static GpioAdapterNRF52 railEnable;
#endif
#if defined(VHAL_BENCH_USB) || defined(VHAL_RING_STORE_DOWNLOAD) || defined(VHAL_USB_NETWORK)
	// The USB device controller. The USB demos set its events through their device core; InitUsb() starts it.
	static AUsb usbAdapter;
#endif


public:
	// Starts the clock and the tick, and drives the rail high. The rail is given time to settle before the caller uses the flash. The result
	// is kept for GetInitStatus(), so Application can stop when the clock did not start.
	static ResultStatus Init();

	// The result of Init(). Before Init() it is noInit.
	static ResultStatus GetInitStatus();

#if defined(VHAL_BENCH_USB) || defined(VHAL_RING_STORE_DOWNLOAD) || defined(VHAL_USB_NETWORK)
	// Enables the USBD and POWER interrupt lines and starts the USB adapter with the endpoint numbers the USB demos use. Called after Init(),
	// before the USB device starts.
	static ResultStatus InitUsb();
#endif
};
