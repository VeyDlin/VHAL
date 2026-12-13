#pragma once
#include <Bsp.h>


// The board self-test of the analog, flash and power adapters of the nRF52840 port. It prints PASS and FAIL lines and a summary over RTT
// (channel 0). It needs no wiring except the one probe pin of the comparator test (see DemoAnalogTest.cpp). The lead runs it on the board;
// the flash pages it uses are the ones named in DemoAnalogTest.cpp, and the lead confirms them before the run.
namespace DemoAnalogTest {


// Runs the checks in order and prints the summary. Called from Application::Init when VHAL_ANALOG_TEST is defined.
void Run();


}
