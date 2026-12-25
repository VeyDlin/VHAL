#pragma once
#include <Bsp.h>


class Application {
public:
	// Starts the demo the build selected: DemoUsbNetwork for VHAL_DEMO_USB_NETWORK, DemoVubPsram for VHAL_DEMO_VUB_PSRAM, DemoUsbCdc otherwise. Called once from main, after
	// Bsp::Init(). When the clock did not start, it stops in a loop, as the board has no USB to report on.
	static void Init();
};
