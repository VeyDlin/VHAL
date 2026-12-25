#pragma once
// The generation of a slot. A handle keeps the generation of its slot, and a stale handle names a slot whose generation has moved on, so every
// table (TCP connections, TCP listeners and UDP sockets) counts it the same way: the generation goes up by one at each new use of the slot, from 1
// to 65535, and 0 is skipped, so that no handle with 0 names a live slot.
#include <Utilities/DataTypes.h>


namespace TcpIp {


// The generation after the given one (1 to 65535, with 0 skipped).
constexpr uint16 NextSlotGeneration(uint16 generation) {
	uint16 next = static_cast<uint16>(generation + 1U);
	if (next == 0U) {
		next = 1U;
	}

	return next;
}


}
