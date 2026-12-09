#pragma once
#include <Utilities/DataTypes.h>


// First-fit placement of a block in a memory that a port shares among its endpoints: the FIFO RAM of the OTG HS core (USBDwc2ESP.h).
// A copy of the STM32 helper (Port/STM32/Common/PortBlockSearch.h), kept in this port so the ESP32 port includes no STM32 header. The
// port keeps the blocks it has placed. The search starts at the first address of the memory's free part, steps past each held block
// that the candidate overlaps to the next aligned address, and takes the first place that is clear of every held block and fits below
// the limit.
namespace PortBlockSearchESP {


// Gives the end of a held block that the candidate [start, start + size) overlaps, or 0 when none does. The context is the port's own
// state, passed back unchanged.
using ConflictEnd = uint32 (*)(const void* context, uint32 start, uint32 size);


// The end of the block [blockStart, blockStart + blockSize) when the candidate [start, start + size) overlaps it, or 0 when it does not.
inline uint32 OverlapEnd(uint32 start, uint32 size, uint32 blockStart, uint32 blockSize) {
	const bool overlap = start < blockStart + blockSize && blockStart < start + size;
	return overlap ? blockStart + blockSize : 0;
}


// Sets address to the first aligned address from first at which size units fit below limit, clear of every held block, and returns
// true. Returns false, and leaves address as it was, when no place fits. The alignment is in units and is a power of two.
inline bool FindFirstFit(uint32 first, uint32 limit, uint32 size, uint32 alignment, ConflictEnd conflict, const void* context, uint32& address) {
	uint32 candidate = first;
	while (candidate + size <= limit) {
		const uint32 conflictEnd = conflict(context, candidate, size);
		if (conflictEnd == 0) {
			address = candidate;
			return true;
		}

		candidate = (conflictEnd + alignment - 1) & ~(alignment - 1);
	}

	return false;
}


}
