#include "SizeLink.h"
#include <array>
#include <cstddef>


// The baseline of the packet rows: the loop and the packet link with nothing on it. A packet is sent and the link is polled, so the
// link's code is in the program. The BLE rows subtract this program, so the link cancels and only the protocol and the bootloader remain.
SizePacketLink sizeLink;


void SizeRun() {
	std::array<uint8, 20> payload{};
	uint64 tick = sizeClock;
	for (std::size_t index = 0; index < payload.size(); index++) {
		payload[index] = static_cast<uint8>(tick + index);
	}

	(void)sizeLink.SendPacket(payload);
	SizeRound(sizeLink);
}
