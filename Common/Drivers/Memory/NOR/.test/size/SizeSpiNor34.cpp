#include <Drivers/Interface/FlashBus/SpiFlashBus.h>
#include <Drivers/Memory/NOR/IC/W25M512JW.h>
#include <Drivers/Memory/NOR/SpiNor.h>
#include <Utilities/DataTypes.h>
#include <cstddef>
#include <span>
#include "SizeStub.h"

// The same operations as SizeSpiNor3, run on both policies over the stacked part: the 3-byte driver and the 4-byte driver. The
// difference from SizeSpiNor3 is the cost of the 4-byte policy and of the die select of the stacked part.


uint64 SizeRun(const uint8* data, std::size_t length) {
	SizeSpi spi;
	SpiFlashBus<SizeSpi> bus(spi);
	SpiNor<Address3>::Config config3;
	config3.part = &SpiNorIC::W25M512JW;
	SpiNor<Address3> narrow(bus, config3);

	SpiNor<Address4>::Config config4;
	config4.part = &SpiNorIC::W25M512JW;
	SpiNor<Address4> wide(bus, config4);

	uint64 sum = static_cast<uint64>(narrow.Init()) + static_cast<uint64>(wide.Init()) + length;
	RawFlashAddress address;
	address.unit = data[0];
	std::span<const uint8> page(data, 16);
	std::span<uint8> buffer(const_cast<uint8*>(data), 16);

	sum += static_cast<uint64>(narrow.Erase(address));
	sum += static_cast<uint64>(narrow.Program(address, page));
	sum += static_cast<uint64>(narrow.WaitReady(5));
	sum += static_cast<uint64>(narrow.Read(address, buffer));

	sum += static_cast<uint64>(wide.Erase(address));
	sum += static_cast<uint64>(wide.Program(address, page));
	sum += static_cast<uint64>(wide.WaitReady(5));
	sum += static_cast<uint64>(wide.Read(address, buffer));
	return sum;
}
