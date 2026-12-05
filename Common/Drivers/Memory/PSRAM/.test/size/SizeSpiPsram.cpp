#include <Drivers/Interface/FlashBus/SpiFlashBus.h>
#include <Drivers/Memory/PSRAM/IC/APS6404L.h>
#include <Drivers/Memory/PSRAM/SpiPsram.h>
#include <Utilities/DataTypes.h>
#include <cstddef>
#include <span>
#include "SizeStub.h"

// The PSRAM driver on the plain bus: initialise, write, read and an ID read. The stub answers 0xFF, so Init reports notExist and
// the data calls return noInit; the code of every call is still linked.


uint64 SizeRun(const uint8* data, std::size_t length) {
	SizeSpi spi;
	SpiFlashBus<SizeSpi> bus(spi);
	SpiPsram::Config config;
	config.part = &SpiPsramIC::APS6404L;
	config.clockHz = 25'000'000;
	config.ceMaxUs = 8;
	SpiPsram psram(bus, config);

	uint64 sum = static_cast<uint64>(psram.Init()) + length;
	std::span<const uint8> page(data, 16);
	std::span<uint8> buffer(const_cast<uint8*>(data), 16);
	sum += static_cast<uint64>(psram.Write(0x3F0, page));
	sum += static_cast<uint64>(psram.Read(0x3F0, buffer));
	SpiPsramIdentity identity;
	sum += static_cast<uint64>(psram.Identify(identity));
	return sum;
}
