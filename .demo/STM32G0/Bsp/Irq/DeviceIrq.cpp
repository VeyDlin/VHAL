#include "DeviceIrq.h"
#include <Bsp.h>


void USART1_IRQHandler() {
	Bsp::consoleSerial.IrqHandler();
}
