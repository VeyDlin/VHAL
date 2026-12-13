#include <VHAL.h>
#include <Stm32F1SpiSim.h>
#include <Adapter/Port/STM32/F1/SpiAdapterF1.h>
#include "SpiAdapterScenarios.h"


// Host tests of the F1 SPI adapter: the scenarios of SpiAdapterScenarios.h on the F1 register model.


int main() {
	return SpiAdapterScenarios::RunSpiScenarios<SpiAdapterF1>("F1");
}
