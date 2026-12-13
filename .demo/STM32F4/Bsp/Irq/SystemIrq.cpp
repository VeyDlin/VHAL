#include <Irq/SystemIrq.h>
#include <Bsp.h>


// The 1 ms tick. The USB port keeps its own timeouts and its driven-resume count from the same tick.
extern "C" void SysTick_Handler(void) {
	System::TickHandler();
	Bsp::usbAdapter.TickHandler();
}


extern "C" void HardFault_Handler(void) {
	while (true) {}
}
