#pragma once
// Host stand-in for the VHAL umbrella header, for the BQ34Z100 host tests. The fixed-width types, Result and the status macro come
// from the library; this file declares the I2C bus the driver takes by pointer, so a test can subclass it.
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>


class AI2C {
public:
	virtual ~AI2C() = default;

	virtual ResultStatus WriteByteArray(uint8 device, uint16 address, uint8 addressSize, uint8* writeData, uint32 dataSize) = 0;
	virtual ResultStatus ReadByteArray(uint8 device, uint16 address, uint8 addressSize, uint8* readData, uint32 dataSize) = 0;
};
