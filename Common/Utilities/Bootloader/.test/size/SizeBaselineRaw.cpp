#include "SizeLink.h"
#include <array>
#include <cstddef>


// The baseline of the raw rows: the loop and the raw link with nothing on it. The link is sent to and polled, so its code is in the
// program. The raw row subtracts this program, so the link cancels.
SizeRawLink sizeLink;


void SizeRun() {
	std::array<uint8, 20> payload{};
	uint64 tick = sizeClock;
	for (std::size_t index = 0; index < payload.size(); index++) {
		payload[index] = static_cast<uint8>(tick + index);
	}

	(void)sizeLink.SendData(payload);
	SizeRound(sizeLink);
}
