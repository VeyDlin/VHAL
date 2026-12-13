#pragma once
#include <Bsp.h>


class Application {
public:
	// Starts the demo the board runs. Called once from main, after Bsp::Init(). When the BSP did not start, it stops in a loop, as the
	// board has no console to report on.
	static void Init();
};
