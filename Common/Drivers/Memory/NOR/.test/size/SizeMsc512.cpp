#include <Drivers/Interface/FlashBus/SpiFlashBus.h>
#include <Drivers/Interface/USB/Class/MSC/MscFunction.h>
#include <Drivers/Memory/BlockDevice/RawFlashBlockDevice.h>
#include <Drivers/Memory/NOR/IC/W25Q128JV.h>
#include <Drivers/Memory/NOR/SpiNor.h>
#include <Utilities/DataTypes.h>
#include <cstddef>
#include <span>
#include "SizeStub.h"

// The mass storage function over the 512-byte block adapter over the 3-byte driver, as a static object, so its 512-byte data buffer is
// in the program's RAM. The row is the program minus the block adapter row of the same block size: the code and the RAM the function
// adds to the adapter.


namespace {


SizeSpi spi;
SpiFlashBus<SizeSpi> bus(spi);


SpiNor<Address3>::Config MakeFlashConfig() {
	SpiNor<Address3>::Config config;
	config.part = &SpiNorIC::W25Q128JV;
	return config;
}


SpiNor<Address3> flash(bus, MakeFlashConfig());


RawFlashBlockDevice::Config MakeBlockConfig() {
	RawFlashBlockDevice::Config config;
	config.blockSize = 512;
	return config;
}


RawFlashBlockDevice disk(flash, MakeBlockConfig());


constexpr MscIdentity Identity{ "VHAL", "Flash disk", "1.00", true };


MscFunction<512> function(std::span<const uint8>(), std::span<const uint8>(), disk, Identity);


}


uint64 SizeRun(const uint8* data, std::size_t length) {
	uint64 sum = static_cast<uint64>(disk.Attach()) + length;
	std::span<const uint8> block(data, 16);
	sum += static_cast<uint64>(disk.Write(static_cast<uint32>(data[0]), block));
	sum += static_cast<uint64>(disk.Sync());
	sum += static_cast<uint64>(disk.GetBlockCount());
	sum += static_cast<uint64>(function.SetEjectDelegate(MscFunction<512>::EjectDelegate()));
	function.OnBusReset();
	return sum;
}
