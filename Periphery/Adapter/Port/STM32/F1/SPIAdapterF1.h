#pragma once
#include <Adapter/Port/STM32/Common/SPIAdapterSpi.h>



using ASPI = class SPIAdapterF1;


// The SPI of the STM32F1 (SPI v1). The F1 has no TI frame format and no protocol setting, so the shared adapter's defaults stand.
class SPIAdapterF1: public SPIAdapterSpi {
public:
	SPIAdapterF1() { }

	SPIAdapterF1(SPI_TypeDef *spi, uint32 busClock = 0):SPIAdapterSpi(spi, busClock) {

	}
};
