#pragma once
#include <Bsp.h>


// The application of the nRF52840 demos. The demo is chosen at build time by the target's macro: VHAL_BENCH_USB runs the USB bench,
// VHAL_RING_STORE the ring store, VHAL_RING_STORE_DOWNLOAD the ring store download, VHAL_TIMING_TEST the timing self-test,
// VHAL_I2C_SLAVE the I2C slave, VHAL_USB_NETWORK the TCP/IP network over USB (on FreeRTOS), and the NOR test runs otherwise.
class Application {
public:
	// Runs the demo. Called once from main, after Bsp::Init(). When the BSP did not start, it stops in a loop, as the board has no
	// console to report on. Otherwise the demo runs and the board then idles.
	static void Init();
};
