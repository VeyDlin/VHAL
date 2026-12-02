#pragma once
#include <Drivers/Memory/NOR/SpiNorChip.h>


// The Winbond W25Q128JV: 128 Mbit, 16 MiB, Rev I (23 August 2021). The ID bytes are from the Manufacturer and Device Identification
// table (8.1.1, printed page 21): 9Fh gives EFh, 70h and 18h for the IM/JM ordering options. The operation maxima are the AC
// characteristics (9.6, printed page 65, tPP, tSE, tBE1, tBE2 and tCE): 3 ms, 400 ms, 1,600 ms, 2,000 ms and 200 s. Source record:
// the flash track's sources file.


namespace SpiNorIC {


inline constexpr SpiNorChip W25Q128JV{
	.jedecId = { 0xEF, 0x70, 0x18 },
	.alternateJedecId = { 0xEF, 0x40, 0x18 },
	.capacity = 16u * 1024u * 1024u,
	.pageBytes = 256,
	.sectorBytes = 4096,
	.programMaxMs = 3,
	.sectorEraseMaxMs = 400,
	.block32EraseMaxMs = 1600,
	.block64EraseMaxMs = 2000,
	.chipEraseMaxMs = 200000
};


}
