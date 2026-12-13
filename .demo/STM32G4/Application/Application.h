#pragma once
#include <Bsp.h>


// Starts the demo that the build selected with VHAL_DEMO (see CMakeLists.txt). Only that demo is compiled, so main() stays the same
// whichever demo runs.
class Application {
public:
	// Starts the demo. Called once from main, after Bsp::Init(). The result of Bsp::Init() for USART1 is read with GetInitStatus() and
	// handed to the demo: without a working console the demo still runs.
	static void Init();
};
