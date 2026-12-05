#pragma once
#include <Drivers/Memory/EEPROM/SpiEepromChip.h>


// The Microchip 25AA256 and 25LC256: 256 Kbit serial EEPROMs, 32768 bytes in 64-byte pages with a 16-bit address. The 25AA256 runs from
// 1.8 V, and the 25LC256 from 2.5 V; the three supply ranges are the ones of the datasheet. Source: Microchip DS20001822J, Device Selection
// Table (page size; the 25LC256 is rated from 2.5 V, so a 25LC256 is not configured below 2500 mV), Table 1-2 (FCLK, item 1; TWC, item 20), Table 3-1 (instruction set), Table 3-2 (status register: WPEN bit 7, BP1 bit 3,
// BP0 bit 2) and Table 3-3 (array protection: BP1 BP0 = 01 the upper quarter, 10 the upper half, 11 the whole array).
namespace SpiEepromIC {
	inline constexpr SpiEepromChip Microchip25xx256{
		.capacity = 32768,
		.pageBytes = 64,
		.addressBytes = 2,
		.addressBit8InOpcode = false,
		.writeCycleMs = 5,
		.protectedStart = { 32768, 0x6000, 0x4000, 0 },
		.supplies = {{
			{ 1800, 3000000 },
			{ 2500, 5000000 },
			{ 4500, 10000000 }
		}}
	};
}
