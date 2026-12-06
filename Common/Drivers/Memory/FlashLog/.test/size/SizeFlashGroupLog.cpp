#include <Drivers/Memory/FlashLog/FlashGroupLog.h>
#include <Drivers/Memory/RawFlash/InternalFlash.h>
#include <Utilities/DataTypes.h>
#include <cstddef>
#include <span>
#include "SizeAdapter.h"

// The group flash log over the MCU flash: the internal flash as an IRawFlash over a region of 64 KB, and a log of 32-byte payloads on it.
// The program calls Init, Write, WriteGroup, Read and Remove, so the code of each is linked. The adapter is a stub, and no program is run.


uint64 SizeRun(const uint8* data, std::size_t length) {
	SizeFlashAdapter adapter;
	InternalFlash<SizeFlashAdapter> part;
	InternalFlash<SizeFlashAdapter>::FlashRegion region;
	region.start = 0x08010000UL;
	region.size = 0x00010000UL;

	uint64 sum = static_cast<uint64>(part.Init(adapter, region, 0x08000000UL, 0x45670123UL, 0xCDEF89ABUL)) + length;

	FlashGroupLog<32> log;
	sum += static_cast<uint64>(log.Init(part));

	std::span<const uint8> payload(data, 16);
	sum += static_cast<uint64>(log.Write(7, payload));

	FlashGroupLog<32>::GroupItem item;
	item.key = 8;
	item.payload = payload;
	auto group = [&item](uint32 index) -> FlashGroupLog<32>::GroupItem {
		(void)index;
		return item;
	};
	sum += static_cast<uint64>(log.WriteGroup(2, group));

	std::span<uint8> buffer(const_cast<uint8*>(data), 16);
	uint32 valueLength = 0;
	sum += static_cast<uint64>(log.Read(7, buffer, valueLength));
	sum += static_cast<uint64>(log.Remove(7));
	return sum + valueLength;
}
