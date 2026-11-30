#pragma once
// The host tests' clock for the F4 adapters. The clock is System::tickLow, which GetTick32 reads inline as it does on a port, and
// simTickHigh holds the bits above it, so GetTick gives the full 64-bit count. Nothing counts by wall time. Each read of a
// peripheral flag calls SimStepTick, and a wait loop reads a flag on every pass, so a wait ends after its timeout in polls.
// That gives the same result on a slow machine, and a test chooses its timeout and its start tick.
#include <System/System.h>


inline uint32 simTickHigh = 0;


// Advances the clock by one tick, which is one millisecond. A low word that wraps carries into simTickHigh.
inline void SimStepTick() {
	uint32 before = System::tickLow;
	System::tickLow = before + 1;
	if (System::tickLow < before) {
		simTickHigh++;
	}
}
