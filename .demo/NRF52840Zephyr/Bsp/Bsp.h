#pragma once
#include <VHAL.h>


// Board support of the nRF52840 Zephyr demo. Zephyr starts the clock, the kernel and the RTT console (the board's defconfig). The BSP
// starts VHAL's System, which connects the console and the millisecond delays to the kernel. No pin is used, so the board has no
// board.c, and the board's UICR is never written.
class Bsp {
public:
	// Starts VHAL's System on Zephyr. Called once from main, before the application uses the console or a delay.
	static void Init();
};
