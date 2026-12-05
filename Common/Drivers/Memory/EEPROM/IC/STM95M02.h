#pragma once
#include <Drivers/Memory/EEPROM/SpiEepromChip.h>


// The STMicroelectronics M95M02E-F: 2 Mbit (256 Kbytes) serial EEPROM in 256-byte pages with a 24-bit address, of which the top six
// bits are don't care. The identification page is outside the array and is not used here. The write cycle (tW) is 3.5 ms, which is
// rounded up to 4 ms. Source: STMicroelectronics DS14013 Rev 3, the features (page size, write cycle), Table 2 (write-protected block
// size: BP1 BP0 = 01 the upper quarter, 10 the upper half, 11 the whole array), Table 4 (instruction set), Figure 7 (status register:
// SRWD bit 7, BP1 bit 3, BP0 bit 2) and Table 10 (fC by supply range, and tW).
namespace SpiEepromIC {
	inline constexpr SpiEepromChip STM95M02{
		.capacity = 262144,
		.pageBytes = 256,
		.addressBytes = 3,
		.addressBit8InOpcode = false,
		.writeCycleMs = 4,
		.protectedStart = { 262144, 0x30000, 0x20000, 0 },
		.supplies = {{
			{ 1700, 5000000 },
			{ 2500, 10000000 },
			{ 4500, 16000000 }
		}}
	};
}
