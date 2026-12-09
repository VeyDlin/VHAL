#pragma once


namespace DemoVubSd {
	// Initializes the microSD card, starts the USB device (the vendor bulk interface with WinUSB and its VUB requests stack) and runs them.
	// It does not return, so it runs on its own task. The caller has run BSP::Init(). A transfer is refused while the card is not ready.
	void Run();
}
