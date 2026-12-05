#pragma once
#include <Drivers/Memory/EEPROM/SpiEepromChip.h>


// The Microchip 25AA040A and 25LC040A: 4 Kbit serial EEPROMs, 512 bytes in 16-byte pages with a nine-bit address. The ninth bit (A8) is
// bit 3 of the READ (0000 A8 011) and WRITE (0000 A8 010) opcodes. The 25AA040A runs from 1.8 V, and the 25LC040A from 2.5 V; the three
// supply ranges are the ones of the datasheet. Source: Microchip DS20001827J, Device Selection Table and Features (page size, 512 x 8
// organization; the Device Selection Table rates the 25LC040A from 2.5 V, so a 25LC040A is not configured below 2500 mV), Table 1-2 (FCLK, item 1; TWC, item 20), Table 3-1 (instruction set), Table 3-2 (status register) and Table 3-3 (array
// protection: BP1 BP0 = 01 the upper quarter, 10 the upper half, 11 the whole array).
namespace SpiEepromIC {
	inline constexpr SpiEepromChip Microchip25xx040A{
		.capacity = 512,
		.pageBytes = 16,
		.addressBytes = 1,
		.addressBit8InOpcode = true,
		.writeCycleMs = 5,
		.protectedStart = { 512, 0x180, 0x100, 0 },
		.supplies = {{
			{ 1800, 3000000 },
			{ 2500, 5000000 },
			{ 4500, 10000000 }
		}}
	};
}
