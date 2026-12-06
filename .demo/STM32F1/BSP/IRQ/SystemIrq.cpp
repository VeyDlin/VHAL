#include <IRQ/SystemIrq.h>
#include <BSP.h>


// The 1 ms tick. System keeps the millisecond count that the uptime command reads.
extern "C" void SysTick_Handler(void) {
	System::TickHandler();
}


extern "C" void HardFault_Handler(void) {
	while (true) {}
}
