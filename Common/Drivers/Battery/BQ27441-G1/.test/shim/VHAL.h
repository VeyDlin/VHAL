#pragma once
// Host stand-in for the VHAL umbrella header, for the BQ27441 host tests. The shared shim supplies the System functions; this file
// declares the I2C bus the driver takes by reference. The tests subclass it to simulate the gauge (TestBQ27441Layout.cpp).
#include "../../../../../../.test/shim/VHAL.h"
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstdint>


class AI2C {
public:
	virtual ~AI2C() = default;

	virtual ResultStatus WriteByteArray(uint8 device, uint16 address, uint8 addressSize, uint8* writeData, uint32 dataSize) = 0;
	virtual ResultStatus ReadByteArray(uint8 device, uint16 address, uint8 addressSize, uint8* readData, uint32 dataSize) = 0;
};
