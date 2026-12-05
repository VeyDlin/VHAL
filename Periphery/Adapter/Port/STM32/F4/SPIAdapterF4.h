#pragma once
#include <Adapter/Port/STM32/Common/SPIAdapterSpi.h>



using ASPI = class SPIAdapterF4;


// The SPI of the STM32F4. The F4 has the TI frame format, so the protocol is set to Motorola and the frame-format flag is served.
class SPIAdapterF4: public SPIAdapterSpi {
public:
	SPIAdapterF4() { }

	SPIAdapterF4(SPI_TypeDef *spi, uint32 busClock = 0):SPIAdapterSpi(spi, busClock) {

	}


protected:
	virtual void ConfigureProtocol() override {
		LL_SPI_SetStandard(spiHandle, LL_SPI_PROTOCOL_MOTOROLA);
	}



	virtual bool IsFrameFormatFlagSet() override {
		return LL_SPI_IsActiveFlag_FRE(spiHandle);
	}



	virtual void ClearFrameFormatFlag() override {
		LL_SPI_ClearFlag_FRE(spiHandle);
	}
};
