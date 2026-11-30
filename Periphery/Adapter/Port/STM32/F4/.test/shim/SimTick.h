#pragma once
// The host tests' clock for the F4 adapters. The clock is System::tickLow, which GetTick32 reads inline as it does on a port, and
// simTickHigh holds the bits above it, so GetTick gives the full 64-bit count. Nothing counts by wall time. Each read of a
// peripheral flag calls SimStepTick, and a wait loop reads a flag on every pass, so a wait ends after its timeout in polls.
// That gives the same result on a slow machine, and a test chooses its timeout and its start tick.
#include <System/System.h>


inline uint32 simTickHigh = 0;

// The depth of the critical sections the port has open (System::CriticalSection). While it is not zero the interrupt line is masked:
// a model of the USB interrupt does not run inside a section.
inline int simCriticalDepth = 0;

// The most flag reads one test binary may make. A test's waits end by their timeouts in far fewer reads, so a wait that does not end
// passes this count within a fraction of a second, and the run aborts there and fails, instead of hanging.
inline constexpr uint64 simStepCap = 10000000;

inline uint64 simStepCount = 0;


// Advances the clock by one tick, which is one millisecond. A low word that wraps carries into simTickHigh.
inline void SimStepTick() {
	simStepCount++;
	if (simStepCount > simStepCap) {
		System::Abort("the simulated clock reached its step cap: a wait did not end by its timeout", __FILE__, __LINE__);
	}

	uint32 before = System::tickLow;
	System::tickLow = before + 1;
	if (System::tickLow < before) {
		simTickHigh++;
	}
}
