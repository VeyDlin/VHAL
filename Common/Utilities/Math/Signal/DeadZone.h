#pragma once
#include <VHAL.h>
#include <Utilities/Math/IQMath/IQ.h>


// The dead zone: y = x - upper above the window, y = x - lower below it, and 0 inside, so the output is continuous and memoryless. The
// symmetric zone of half-width d is lower = -d, upper = d, which gives y = sign(x) max(|x| - d, 0). The precondition lower <= upper is
// documented, not checked: the function is on hot paths and has no exception path. Source: Astrom and Murray, Feedback Systems, the
// dead-zone nonlinearity.
template<RealType T>
constexpr T DeadZone(T value, T lower, T upper) {
	if (value > upper) {
		return value - upper;
	}
	if (value < lower) {
		return value - lower;
	}
	return T(0);
}
