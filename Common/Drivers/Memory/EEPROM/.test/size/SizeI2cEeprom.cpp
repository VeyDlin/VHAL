#include <Drivers/Memory/EEPROM/IC/AT24C256C.h>
#include <Drivers/Memory/RandomAccess/IRandomAccessMemory.h>
#include <Utilities/DataTypes.h>
#include <cstddef>
#include <span>
#include "SizeStub.h"

// The I2cEeprom driver alone, through the random-access memory contract: a read and a write, so the range check, the page split,
// the write cycle and the virtual calls of the interface stay in the image.


uint64 SizeRun(const uint8* data, std::size_t length) {
	SizeI2C i2c;
	EEPROM::AT24C256C eeprom(i2c);
	IRandomAccessMemory &memory = eeprom;

	uint8 buffer[16] = {};
	uint64 sum = static_cast<uint64>(memory.Read(0, std::span<uint8>(buffer, 16))) + length;
	sum += static_cast<uint64>(memory.Write(16, std::span<const uint8>(data, 16)));
	return sum;
}
