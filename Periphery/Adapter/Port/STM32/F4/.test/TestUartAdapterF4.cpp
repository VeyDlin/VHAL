#include <VHAL.h>
#include <Stm32UsartSim.h>
#include <Adapter/Port/STM32/F4/UARTAdapterF4.h>
#include <UsartAdapterScenarios.h>


// Host tests of the F4 UART adapter. The scenarios are shared with the F1 adapter, and the register model is shared as well.


int main() {
	return UsartAdapterScenarios::RunUsartScenarios<UARTAdapterF4>("F4");
}
