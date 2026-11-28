#pragma once
#include <VHAL.h>
#include <Utilities/Math/Signal/DutyWindow.h>
#include <cstdint>


// Time-proportional output: a window of Ticks ticks, on for round(duty * Ticks) of them, one contiguous run from the start of the window.
// The caller calls Tick once per tick; duty is in [0, 1] and is latched at each window start. It drives a heater through a relay or a
// solid-state switch whose average power follows the duty.
template<RealType T, std::uint32_t Ticks>
class TimeProportional {
	static_assert(Ticks > 0, "a time-proportional window needs at least one tick");

private:
	SignalDetail::DutyWindow<T, Ticks, 1> window;

public:
	bool Tick(T duty) {
		return window.Tick(duty);
	}
};
