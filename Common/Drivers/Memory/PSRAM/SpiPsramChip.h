#pragma once
#include <Utilities/DataTypes.h>


// The description of one serial PSRAM part: its identification bytes, its geometry, its clock limits and its power-up and reset
// times. The user names the part when the driver is built, and Init refuses an ID that is not the named part's (notRecognized).
struct SpiPsramChip {
	uint8 manufacturer = 0;        // The manufacturer ID byte (9Fh, first byte).
	uint8 kgdPass = 0;             // The known-good-die pass code (9Fh, second byte).
	uint8 densityMask = 0;         // The mask of the density field in the first EID byte.
	uint8 densityCode = 0;         // The masked density code of the part.
	uint32 capacity = 0;           // Bytes in the array.
	uint32 pageBytes = 1024;       // The page: a burst never crosses it in this driver.
	uint32 maxClockHz = 0;         // The part's maximum clock.
	uint32 readIdMaxClockHz = 0;   // The maximum clock of the Read ID command.
	uint32 powerUpUs = 0;          // The power-up time before the first command.
	uint32 resetUs = 0;            // The wait after the Reset command.
};
