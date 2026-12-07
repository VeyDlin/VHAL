#include <Drivers/Bus/FlashBus/SpiFlashBus.h>
#include <Drivers/Memory/NOR/SpiNor.h>
#include <Drivers/Memory/NOR/SpiNorChip.h>
#include <Drivers/Memory/NOR/SpiNorSfdp.h>
#include <Utilities/DataTypes.h>
#include <cstddef>
#include <span>
#include "SizeStub.h"

// The SFDP discovery of a part, then the SPI NOR driver with 3-byte addressing on the built part: the calls of SizeSpiNor3 on the plain
// bus, with the part built by SpiNorSfdp::Discover in place of the named W25Q128JV. The table is read through the stub adapter.


uint64 SizeRun(const uint8* data, std::size_t length) {
	SizeSpi spi;
	SpiFlashBus<SizeSpi> bus(spi);
	SpiNorChip part;
	uint64 sum = static_cast<uint64>(SpiNorSfdp::Discover(bus, 0, part)) + length;

	SpiNor<Address3>::Config config;
	config.part = &part;
	config.busyTimeoutMs = 3;
	SpiNor<Address3> flash(bus, config);

	sum += static_cast<uint64>(flash.Init());
	RawFlashAddress address;
	address.unit = data[0];
	std::span<const uint8> page(data, 16);
	sum += static_cast<uint64>(flash.Erase(address));
	sum += static_cast<uint64>(flash.Program(address, page));
	sum += static_cast<uint64>(flash.WaitReady(3));
	sum += static_cast<uint64>(flash.Read(address, std::span<uint8>(const_cast<uint8*>(data), 16)));
	return sum;
}
