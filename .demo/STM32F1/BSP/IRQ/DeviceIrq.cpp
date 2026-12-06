#include <IRQ/DeviceIrq.h>
#include <BSP.h>


// USART1 raises its receive and error interrupts on this one vector. The adapter serves the whole USART from it.
extern "C" void USART1_IRQHandler(void) {
	BSP::consoleSerial.IrqHandler();
}
