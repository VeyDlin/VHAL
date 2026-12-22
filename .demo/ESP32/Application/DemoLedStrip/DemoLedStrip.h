#pragma once
#include <Bsp.h>


namespace DemoLedStrip {
	// Drives a strip of four WS2812B_SK6812 pixels through the RMT transport on the pin of CONFIG_VHAL_DEMO_LED_STRIP_PIN. It lights one
	// pixel at a time and moves the lit pixel along the strip, one step each 200 ms. A failure is printed with its status, and then the
	// task halts. It does not return, so it runs on its own task. The caller has run Bsp::Init().
	void Run();
}
