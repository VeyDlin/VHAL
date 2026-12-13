#include "DeviceIrq.h"
#include <Bsp.h>


void UART0_Handler() {
	Bsp::uart0.IrqHandler();
}


void ADC_Handler() {
	Bsp::adc.IrqHandler();
}


void WG_DRV_Handler() {
	Bsp::waveGen.IrqHandler();
}


void TIMER0_Handler() {
	Bsp::timer0.IrqHandler();
}
