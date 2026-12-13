#include <Utilities/DataTypes.h>
#include <cstddef>
#include "SizeStub.h"

// One read of 16 bytes made with the adapter's own calls, the command bytes and the data in one chip-select window. The bus probe
// makes the same read through SpiFlashBus; the difference is the cost of the bus interface.


uint64 SizeRun(const uint8* data, std::size_t length) {
	SizeSpi spi;
	uint8 command[4] = { 0x0B, data[0], data[1], data[2] };
	uint8 buffer[16] = {};
	spi.Continuous(true);
	spi.WriteArray(command, 4);
	spi.ReadArray(buffer, 16);
	spi.Continuous(false);
	return static_cast<uint64>(buffer[0]) + length;
}
