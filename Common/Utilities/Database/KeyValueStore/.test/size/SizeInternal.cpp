#include <Drivers/Memory/RawFlash/InternalFlash.h>
#include <Utilities/DataTypes.h>
#include <cstddef>
#include <span>
#include "SizeAdapter.h"

// The internal flash as an IRawFlash alone, over the same 64 KB region: Init, a read of 16 bytes, and a program and its wait. The
// cost of the key-value store is the store's probe minus this one.


uint64 SizeRun(const uint8* data, std::size_t length) {
	SizeFlashAdapter adapter;
	InternalFlash<SizeFlashAdapter> part;
	InternalFlash<SizeFlashAdapter>::FlashRegion region;
	region.start = 0x08010000UL;
	region.size = 0x00010000UL;

	uint64 sum = static_cast<uint64>(part.Init(adapter, region, 0x08000000UL, 0x45670123UL, 0xCDEF89ABUL)) + length;

	std::span<uint8> buffer(const_cast<uint8*>(data), 16);
	RawFlashAddress address;
	address.unit = data[0];
	sum += static_cast<uint64>(part.Read(address, buffer));

	std::span<const uint8> page(data, 16);
	sum += static_cast<uint64>(part.Program(address, page));
	sum += static_cast<uint64>(part.WaitReady(3));
	return sum;
}
