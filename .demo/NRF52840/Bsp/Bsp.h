#pragma once
#include <VHAL.h>
#include <Adapter/Port/Nordic/NRF52/GpioAdapterNRF52.h>
#include <Adapter/Port/Nordic/NRF52/SpiAdapterNRF52.h>


// Board support of the nRF52840 demo: the clock and the 1 ms tick (the port's System::Init), the external rail, and the SPI NOR flash.
//
// The wiring of the flash and the rail, as pin numbers (port * 32 + pin):
//   flash chip select   P0.02 (2)
//   flash SCK           P1.15 (47)
//   flash MISO          P1.13 (45)
//   flash MOSI          P1.11 (43)
//   rail enable         P0.13 (13), an output driven high at start: it switches the external 3.3 V rail of a module that has one.
//
// The flash is on SPIM3. The console is RTT (DemoNor), so no UART pin is used.
class Bsp {
public:
	// The flash chip select, the flash bus and the rail enable. The bus takes the chip select as its Parameters::chipSelectPin.
	static GpioAdapterNRF52 flashChipSelect;
	static SpiAdapterNRF52 flashSpi;
	static GpioAdapterNRF52 railEnable;


public:
	// Starts the clock and the tick, and drives the rail high. The rail is given time to settle before the caller uses the flash.
	static ResultStatus Init();
};
