#pragma once
#include <Bsp.h>


namespace DemoUsbBench {
	// The USB benchmark device: starts the USB device, pumps it from the main loop, runs the flash fill and the flash source's reads from the
	// main loop, handles the Reconnect request and prints the state changes and one status line per second to System::console (RTT).
	// It returns only when the USB adapter or the device cannot start, and the caller then idles. initStatus is the result of BSP::Init().
	void Run(ResultStatus initStatus);
}
