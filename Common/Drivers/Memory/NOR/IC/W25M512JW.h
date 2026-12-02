#pragma once
#include <Drivers/Memory/NOR/SpiNorChip.h>


// The Winbond W25M512JW-IQ: 512 Mbit as two stacked 256 Mbit dies, W25M512JW-IQ Rev C (24 December 2018). The JEDEC ID is 9Fh
// EFh, 61h, 19h (8.1.1, printed page 24). The die select is C2h with one byte, the Die ID#, and die 0 is active after power-up
// (8.2.1, printed page 30). The maxima are the AC characteristics (extract lines 3547 to 3555): tPP 5 ms, tSE 400 ms, tBE1
// 1,600 ms, tBE2 2,000 ms, and the single die chip erase 400 s for one 256 Mbit die. The 4-byte opcodes of the part are in
// the Table 1 rows (printed page 25). Source record: the flash track's sources file.


namespace SpiNorIC {


inline constexpr SpiNorChip W25M512JW{
	.jedecId = { 0xEF, 0x61, 0x19 },
	.capacity = 64u * 1024u * 1024u,
	.dieCount = 2,
	.pageBytes = 256,
	.sectorBytes = 4096,
	.programMaxMs = 5,
	.sectorEraseMaxMs = 400,
	.block32EraseMaxMs = 1600,
	.block64EraseMaxMs = 2000,
	.chipEraseMaxMs = 400000
};


}
