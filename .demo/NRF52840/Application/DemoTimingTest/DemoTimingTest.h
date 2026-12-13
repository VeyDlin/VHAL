#pragma once


// The board self-test of the nRF52840 timing adapters: TIMER, RTC, RNG, and the watchdog (WDT) when VHAL_TIMING_TEST_WDT is set. It prints a
// PASS or FAIL line for each check, and a summary, over RTT channel 0. It needs no wiring, and it uses no pin.
namespace DemoTimingTest {


// Runs the self-test once. The watchdog phase, when it is built in, runs last and resets the chip: the next boot reads the reset reason
// and reports the watchdog reset instead of running the tests again.
void Run();


}
