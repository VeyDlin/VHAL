#include <VHAL.h>
#include <Stm32SpiSim.h>
#include <Adapter/Port/STM32/F4/SPIAdapterF4.h>
#include <SpiAdapterScenarios.h>


// Host tests of the F4 SPI adapter. The scenarios are shared with the F1 adapter, and the register model is shared as well.


int main() {
	return SpiAdapterScenarios::RunSpiScenarios<SPIAdapterF4>("F4");
}
