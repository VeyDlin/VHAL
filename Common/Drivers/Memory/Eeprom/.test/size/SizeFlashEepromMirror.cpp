#include <Drivers/Memory/Eeprom/FlashEeprom.h>
#include <Drivers/Memory/RawFlash/InternalFlash.h>
#include <Utilities/DataTypes.h>
#include <cstddef>
#include <span>
#include "../../../../../Utilities/Database/KeyValueStore/.test/size/SizeAdapter.h"

// FlashEeprom with the mirror lookup, over the key-value store over the internal flash: Init, which fills the mirror, a write that merges a
// chunk, and a read. The emulation's cost is this probe minus the store probe.


uint64 SizeRun(const uint8* data, std::size_t length) {
	SizeFlashAdapter adapter;
	InternalFlash<SizeFlashAdapter> part;
	InternalFlash<SizeFlashAdapter>::FlashRegion region;
	region.start = 0x08010000UL;
	region.size = 0x00010000UL;

	uint64 sum = static_cast<uint64>(part.Init(adapter, region, 0x08000000UL, 0x45670123UL, 0xCDEF89ABUL)) + length;

	Eeprom::FlashEeprom<64, 8, Eeprom::Lookup::mirror> eeprom;
	sum += static_cast<uint64>(eeprom.Init(part));

	std::span<const uint8> payload(data, 4);
	sum += static_cast<uint64>(eeprom.Write(2, payload));

	std::span<uint8> buffer(const_cast<uint8*>(data), 16);
	sum += static_cast<uint64>(eeprom.Read(0, buffer));
	return sum;
}
