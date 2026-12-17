#pragma once
#include <Bsp.h>


// The application of the nRF52840 Zephyr demo: two VHAL threads that print a counter to the console.
class Application {
public:
	// Creates the two threads and returns. The threads keep running after main returns, so the board keeps printing.
	static void Init();
};
