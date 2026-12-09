#pragma once
#include <Drivers/Memory/PSRAM/SpiPsram.h>
#include <Utilities/Result/ResultStatus.h>


namespace DemoVubPsram {
	// Sets the PSRAM up: SPI1 on PA5 (SCK), PA6 (MISO) and PA7 (MOSI), the chip select on PA4 driven by software, and the APS6404L driver over
	// the bus. The part is initialized once. Until this returns ok, GetPsram() has no capacity and the transfers are refused.
	ResultStatus InitializePsram();

	// The result of InitializePsram(), as the console shows it.
	ResultStatus PsramInitializationStatus();

	// The part. Its capacity is 0 until InitializePsram() has returned ok.
	SpiPsram& GetPsram();
}
