#pragma once


namespace DemoVubPsram {
	// Starts the USB device (the CDC-ACM console and the vendor bulk interface with its VUB requests stack) and runs it. It does not return.
	// The caller has run BSP::Init(). The PSRAM is initialized here, and a transfer is refused while it is not ready.
	void Run();
}
