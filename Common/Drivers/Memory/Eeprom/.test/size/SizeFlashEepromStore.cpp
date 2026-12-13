#include <Utilities/Database/KeyValueStore/KeyValueStore.h>
#include <Drivers/Memory/RawFlash/InternalFlash.h>
#include <Utilities/DataTypes.h>
#include <cstddef>
#include <span>
#include "../../../../../Utilities/Database/KeyValueStore/.test/size/SizeAdapter.h"

// The key-value store with the 8-byte payload of a chunk, over the internal flash: Init, a write, a read and a remove. It is the layer under
// FlashEeprom, so the cost of the emulation is its probe minus this one.


uint64 SizeRun(const uint8* data, std::size_t length) {
	SizeFlashAdapter adapter;
	InternalFlash<SizeFlashAdapter> part;
	InternalFlash<SizeFlashAdapter>::FlashRegion region;
	region.start = 0x08010000UL;
	region.size = 0x00010000UL;

	uint64 sum = static_cast<uint64>(part.Init(adapter, region, 0x08000000UL, 0x45670123UL, 0xCDEF89ABUL)) + length;

	KeyValueStore<8> store;
	sum += static_cast<uint64>(store.Init(part));

	std::span<const uint8> payload(data, 8);
	sum += static_cast<uint64>(store.Write(7, payload));

	std::span<uint8> buffer(const_cast<uint8*>(data), 8);
	uint32 valueLength = 0;
	sum += static_cast<uint64>(store.Read(7, buffer, valueLength));
	sum += static_cast<uint64>(store.Remove(7));
	return sum + valueLength;
}
