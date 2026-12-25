#include <Irq/SystemIrq.h>
#include <Bsp.h>
#ifdef VHAL_RTOS
#include <OS/Rtos.h>
#endif


// The 1 ms tick. The USB port keeps its own timeouts and its driven-resume count from the same tick. With FreeRTOS the kernel's tick runs too.
extern "C" void SysTick_Handler(void) {
	System::TickHandler();
	Bsp::usbAdapter.TickHandler();
#ifdef VHAL_RTOS
	OS::Rtos::HandleSysTickInterrupt();
#endif
}


extern "C" void HardFault_Handler(void) {
	while (true) {}
}
