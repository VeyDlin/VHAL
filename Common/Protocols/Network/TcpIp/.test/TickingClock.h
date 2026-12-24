#pragma once
// The clock of the timeout tests of the TCP module. It moves by one millisecond at each reading, so a wait with a timeout ends, and a test sets
// tickingNowMs where it needs the clock to start.
#include <Utilities/DataTypes.h>


inline uint32 tickingNowMs = 0U;


inline uint32 TickingNowMs() {
	tickingNowMs = tickingNowMs + 1U;
	return tickingNowMs;
}
