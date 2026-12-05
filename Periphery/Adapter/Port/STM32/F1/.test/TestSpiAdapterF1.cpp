#include <VHAL.h>
#include <Stm32SpiSim.h>
#include <Adapter/Port/STM32/F1/SPIAdapterF1.h>
#include <SpiAdapterScenarios.h>


// Host tests of the F1 SPI adapter. The scenarios are shared with the F4 adapter, and the register model is shared as well.


int main() {
	return SpiAdapterScenarios::RunSpiScenarios<SPIAdapterF1>("F1");
}
