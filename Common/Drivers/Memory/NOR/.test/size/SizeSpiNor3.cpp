#include <Drivers/Interface/FlashBus/SpiFlashBus.h>
#include <Drivers/Memory/NOR/IC/W25Q128JV.h>
#include <Drivers/Memory/NOR/SpiNor.h>
#include <Utilities/DataTypes.h>
#include <cstddef>
#include <span>
#include "SizeStub.h"

// The SPI NOR driver with 3-byte addressing on the plain SPI bus, for a 16 MiB part: initialise, erase, program, read and wait. The
// stub adapter is the bus's only SPI. No 4-byte code is instantiated here.


uint64 SizeRun(const uint8* data, std::size_t length) {
	SizeSpi spi;
	SpiFlashBus<SizeSpi> bus(spi);
	SpiNor<Address3>::Config config;
	config.part = &SpiNorIC::W25Q128JV;
	SpiNor<Address3> flash(bus, config);

	uint64 sum = static_cast<uint64>(flash.Init()) + length;
	RawFlashAddress address;
	address.unit = data[0];
	std::span<const uint8> page(data, 16);
	sum += static_cast<uint64>(flash.Erase(address));
	sum += static_cast<uint64>(flash.Program(address, page));
	sum += static_cast<uint64>(flash.WaitReady(3));
	sum += static_cast<uint64>(flash.Read(address, std::span<uint8>(const_cast<uint8*>(data), 16)));
	return sum;
}
