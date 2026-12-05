#include <Drivers/Memory/EEPROM/IC/AT24C256C.h>
#include <Utilities/DataTypes.h>
#include <cstddef>
#include "SizeStub.h"

// The I2cEeprom driver with Record<T>: a record is placed in the writable range, written, read and compared, through the memory
// contract. The row adds the allocator and the wrapper to the driver row.


uint64 SizeRun(const uint8* data, std::size_t length) {
	SizeI2C i2c;
	EEPROM::AT24C256C eeprom(i2c);

	return SizeRecordRun(eeprom, eeprom.GetWritableRange(), data, length);
}
