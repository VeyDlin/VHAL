#pragma once
#include <VHAL.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Math/ConstexprMath.h>
#include <concepts>


namespace Tuning {


// The sine of a dither of Period ticks per cycle, from the second-order recurrence s[n+1] = c s[n] - s[n-1] with c = 2 cos(2 pi / Period).
// The coefficients are computed at compile time, so a tick costs one multiply and one subtraction, with no trigonometric call. The
// recurrence is restarted at every cycle, with the exact start (s[0] = 0 and s[-1] = -sin(2 pi / Period)), so the rounding of one cycle
// does not carry into the next. The bound on the error is derived in the test. Period is at least four ticks.
template<std::floating_point T, uint32 Period>
class DitherOscillator {
	static_assert(Period >= 4, "DitherOscillator: the period must be at least 4 ticks");

private:
	static constexpr T pi = static_cast<T>(3.14159265358979323846L);
	static constexpr T angle = T(2) * pi / static_cast<T>(Period);
	static constexpr T twoCosine = T(2) * ConstexprMath::Cosine<T>(angle);
	static constexpr T sineStart = ConstexprMath::Sine<T>(angle);

	T current = T(0);
	T previous = -sineStart;
	uint32 phase = 0;


public:
	// The sine of the current tick, then the state advances one tick. The first call of a cycle returns zero.
	T Next() {
		const T value = current;
		const T following = twoCosine * current - previous;
		previous = current;
		current = following;

		phase = phase + 1;
		if (phase == Period) {
			phase = 0;
			current = T(0);
			previous = -sineStart;
		}
		return value;
	}


	// The tick within the cycle, from zero to Period - 1.
	uint32 Phase() const {
		return phase;
	}
};


}
