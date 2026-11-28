#pragma once
#include <VHAL.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/Filter/Arithmetic.h>
#include <concepts>
#include <cstdint>


// The window of a duty-cycle modulator, shared by TimeProportional and BurstFiring. A window has Ticks ticks, and its output is on for
// the first onTicks of them. The duty is latched at the start of each window: onTicks = Unit * round(duty * Ticks / Unit), with the
// duty clamped to [0, 1] and ties rounded up. Unit is 1 for a tick that may end anywhere, and 2 for whole mains cycles, which have two
// half-cycles. A duty change takes effect at the next window start, so its delay is at most Ticks ticks.
namespace SignalDetail {


// The number of units of a window that a duty asks for, round(duty * units), for duty in [0, 1] (clamped), ties up. An IQ duty is
// rounded in integers, so the count is exact at any width of the window.
template<RealType T>
constexpr std::uint32_t RoundedUnits(T duty, std::uint32_t units) {
	if constexpr (IQType<T>) {
		int64 raw = duty.raw;
		if (raw <= 0) {
			return 0;
		}
		if (raw >= T::one) {
			return units;
		}
		int64 scaled = FilterArithmetic::RoundShift(raw * static_cast<int64>(units), T::q);
		return static_cast<std::uint32_t>(scaled);
	} else {
		if (!(duty > T(0))) {
			return 0;
		}
		if (duty >= T(1)) {
			return units;
		}
		return static_cast<std::uint32_t>(duty * static_cast<T>(units) + T(0.5));
	}
}


template<RealType T, std::uint32_t Ticks, std::uint32_t Unit>
class DutyWindow {
	static_assert(Ticks > 0, "a window needs at least one tick");
	static_assert(Unit >= 1 && Ticks % Unit == 0, "the window is a whole number of units");

private:
	std::uint32_t tick = 0;
	std::uint32_t onTicks = 0;

public:
	// The output of the next tick: on for the first onTicks ticks of a window.
	bool Tick(T duty) {
		if (tick == 0) {
			onTicks = RoundedUnits<T>(duty, Ticks / Unit) * Unit;
		}
		bool on = tick < onTicks;
		tick = (tick + 1 == Ticks) ? 0 : tick + 1;
		return on;
	}
};


}
