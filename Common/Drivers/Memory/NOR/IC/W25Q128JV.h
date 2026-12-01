#pragma once
#include <Drivers/Memory/NOR/SpiNorChip.h>


// The Winbond W25Q128JV: 128 Mbit, 16 MiB, W25Q128JV-DTR Rev C (March 2018). The ID bytes are from 9Fh (section 8.1.1, extract line
// 1181). The erase maxima are the AC characteristics (section 9.6, extract lines 4032 to 4041): 400 ms, 1,600 ms, 2,000 ms and
// 200 s. The page program maximum is blank in the extract, so it is 0 here and Program has no bound from this table; the driver
// takes the caller's busyTimeoutMs for it. Source record: the flash track's sources file.


namespace SpiNorIC {


inline constexpr SpiNorChip W25Q128JV{
	.jedecId = { 0xEF, 0x70, 0x18 },
	.capacity = 16u * 1024u * 1024u,
	.pageBytes = 256,
	.sectorBytes = 4096,
	.programMaxMs = 0,
	.sectorEraseMaxMs = 400,
	.block32EraseMaxMs = 1600,
	.block64EraseMaxMs = 2000,
	.chipEraseMaxMs = 200000
};


}
