#pragma once
#include <Utilities/DataTypes.h>
#include <array>


// One supply range of a part, from its datasheet AC table: the range starts at minMilliVolts and ends where the next range starts (or at
// the part's maximum supply). The clock is the highest clock the datasheet allows in that range.
struct SpiEepromSupply {
	uint32 minMilliVolts = 0;
	uint32 maxClockHz = 0;
};


// The description of one serial EEPROM part of the 25xx and M95 families: its geometry, its write cycle, the first protected byte of
// each block protect code, and its clock limit for each of its three supply ranges. The user names the part and the supply range when
// the driver is built. A part's values are read from its datasheet, and the part file cites them.
struct SpiEepromChip {
	uint32 capacity = 0;                       // Bytes in the array.
	uint32 pageBytes = 0;                      // Bytes in one page. A write rolls over inside its page, so the driver never sends one across it.
	uint8 addressBytes = 0;                    // Address bytes after the opcode, most significant first: 1 to 3.
	bool addressBit8InOpcode = false;          // The ninth address bit (A8) is bit 3 of the READ and WRITE opcodes, and the address byte is the low eight.
	uint32 writeCycleMs = 0;                   // The longest write cycle (WRITE and WRSR), in whole milliseconds, rounded up.
	std::array<uint32, 4> protectedStart{};    // The first protected byte for each block protect code (BP1:BP0 = 0 to 3). The capacity when none.
	std::array<SpiEepromSupply, 3> supplies{}; // The three supply ranges, lowest first. A part with fewer ranges leaves the unused entries last, as {0, 0}; the driver skips them.
};
