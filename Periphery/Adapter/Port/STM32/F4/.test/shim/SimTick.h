#pragma once
// The host tests' clock for the F4 adapters. The clock is System::tickLow, which GetTick32 reads inline as it does on a port, and
// simTickHigh holds the bits above it, so GetTick gives the full 64-bit count. Nothing counts by wall time. Each read of a
// peripheral flag calls SimStepTick, and a wait loop reads a flag on every pass, so a wait ends after its timeout in polls.
// That gives the same result on a slow machine, and a test chooses its timeout and its start tick.
// The System functions, the tick words and the critical-section depth are defined once, in the shim the USB host tests share.
#include <Drivers/Interface/USB/.test/shim/VHAL.h>


// Selects the model's count as the tick. The shim's default is the wall clock, which the USB tests need.
inline bool SimSelectModelTick() {
	simManualTick = true;
	return true;
}


// Runs during the static initialisation of every test binary that includes this header, before its tests run.
inline const bool simModelTickSelected = SimSelectModelTick();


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
