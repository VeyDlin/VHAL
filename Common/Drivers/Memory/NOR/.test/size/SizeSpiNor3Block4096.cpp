#include <Drivers/Interface/FlashBus/SpiFlashBus.h>
#include <Drivers/Memory/BlockDevice/RawFlashBlockDevice.h>
#include <Drivers/Memory/NOR/IC/W25Q128JV.h>
#include <Drivers/Memory/NOR/SpiNor.h>
#include <Utilities/DataTypes.h>
#include <cstddef>
#include <span>
#include "SizeStub.h"

// The block adapter over the 3-byte driver at the 4096-byte block size, as a static object, so its 4 KB buffer is in the program's RAM.
// The program is the baseline of the mass storage row of the same block size, and the adapter's text and buffer are the cost of layer 3
// over layer 2.


namespace {


SizeSpi spi;
SpiFlashBus<SizeSpi> bus(spi);


SpiNor<Address3>::Config MakeConfig() {
	SpiNor<Address3>::Config config;
	config.part = &SpiNorIC::W25Q128JV;
	return config;
}


SpiNor<Address3> flash(bus, MakeConfig());


RawFlashBlockDevice::Config MakeBlockConfig() {
	RawFlashBlockDevice::Config config;
	config.blockSize = 4096;
	return config;
}


RawFlashBlockDevice disk(flash, MakeBlockConfig());


}


uint64 SizeRun(const uint8* data, std::size_t length) {
	uint64 sum = static_cast<uint64>(disk.Attach()) + length;
	std::span<const uint8> block(data, 16);
	sum += static_cast<uint64>(disk.Write(static_cast<uint32>(data[0]), block));
	sum += static_cast<uint64>(disk.Sync());
	sum += static_cast<uint64>(disk.GetBlockCount());
	return sum;
}
