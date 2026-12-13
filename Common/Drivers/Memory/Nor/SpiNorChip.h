#pragma once
#include <Utilities/DataTypes.h>
#include <array>


// The description of one serial NOR part: its ID bytes, its geometry, and the maxima of its operations. The user names the part
// when the driver is built, and Init refuses an ID that does not match it (notRecognized). A maximum of 0 means it was not read
// from the datasheet, and the operation has no bound from this table.
struct SpiNorChip {
	std::array<uint8, 3> jedecId{};     // Manufacturer, memory type and capacity code (9Fh).
	std::array<uint8, 3> alternateJedecId{}; // The second 9Fh answer of the same part, for its other ordering option. Zeros when there is none.
	bool sfdp = false;                  // True when SpiNorSfdp::Discover built the chip from the part's SFDP table. Identify reports it.
	uint64 capacity = 0;                // Bytes in the array.
	uint32 dieCount = 1;                // Equal dies in the array. A stacked part selects its die with C2h.
	uint32 pageBytes = 256;             // Program unit: a program never crosses it.
	uint32 sectorBytes = 4096;          // The uniform erase unit.
	uint32 programMaxMs = 0;            // Page program maximum.
	uint32 sectorEraseMaxMs = 0;        // 4 KB erase maximum.
	uint32 block32EraseMaxMs = 0;       // 32 KB erase maximum.
	uint32 block64EraseMaxMs = 0;       // 64 KB erase maximum.
	uint32 chipEraseMaxMs = 0;          // Chip erase maximum.
};
