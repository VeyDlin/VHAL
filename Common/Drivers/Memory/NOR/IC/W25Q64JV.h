#pragma once
#include <Drivers/Memory/NOR/SpiNorChip.h>


// The Winbond W25Q64JV: 64 Mbit, 8 MiB, Rev M (24 December 2024). The ID bytes are from the Manufacturer and Device Identification
// table (8.1.1, printed page 21): 9Fh gives EFh, 70h and 17h for the IM/JM ordering options (the IQ/JQ options give EFh, 40h and
// 17h). The operation maxima are the AC characteristics (9.6, printed page 65, tPP, tSE, tBE1, tBE2 and tCE): 3 ms, 400 ms,
// 1,600 ms, 2,000 ms and 100 s. Source record: the flash track's sources file.


namespace SpiNorIC {


inline constexpr SpiNorChip W25Q64JV{
	.jedecId = { 0xEF, 0x70, 0x17 },
	.alternateJedecId = { 0xEF, 0x40, 0x17 },
	.capacity = 8u * 1024u * 1024u,
	.pageBytes = 256,
	.sectorBytes = 4096,
	.programMaxMs = 3,
	.sectorEraseMaxMs = 400,
	.block32EraseMaxMs = 1600,
	.block64EraseMaxMs = 2000,
	.chipEraseMaxMs = 100000
};


}
