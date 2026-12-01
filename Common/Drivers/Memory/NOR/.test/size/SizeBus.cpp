#include <Drivers/Interface/FlashBus/SpiFlashBus.h>
#include <Utilities/DataTypes.h>
#include <cstddef>
#include <span>
#include "SizeStub.h"

// The same read of 16 bytes through the plain SPI bus: the transaction, then the bus's window. See SizeDirect for the baseline.


uint64 SizeRun(const uint8* data, std::size_t length) {
	SizeSpi spi;
	SpiFlashBus<SizeSpi> bus(spi);
	FlashTransaction transaction;
	transaction.opcode = 0x0B;
	transaction.address = static_cast<uint32>(data[0]) << 16 | static_cast<uint32>(data[1]) << 8 | data[2];
	transaction.addressBytes = 3;
	transaction.dummyCycles = 8;
	uint8 buffer[16] = {};
	ResultStatus status = bus.Read(transaction, std::span<uint8>(buffer));
	return static_cast<uint64>(buffer[0]) + length + static_cast<uint64>(status);
}
