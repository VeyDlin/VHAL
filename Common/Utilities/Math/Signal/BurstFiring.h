#pragma once
#include <VHAL.h>
#include <Utilities/Math/Signal/DutyWindow.h>
#include <cstdint>


// Burst firing: a window of HalfCycles mains half-cycles, with the load switched only at zero crossings, so the caller calls Tick at every
// zero crossing. The on-run is a whole number of cycles, onHalfCycles = 2 round(duty * HalfCycles / 2), so the positive and the negative
// half-cycles are equal in number and the load carries no DC. The duty step is 2 / HalfCycles, which is why HalfCycles is even.
template<RealType T, std::uint32_t HalfCycles>
class BurstFiring {
	static_assert(HalfCycles % 2 == 0, "whole cycles need an even count of half-cycles");
	static_assert(HalfCycles > 0, "a burst window needs at least one half-cycle");

private:
	SignalDetail::DutyWindow<T, HalfCycles, 2> window;

public:
	bool Tick(T duty) {
		return window.Tick(duty);
	}
};
