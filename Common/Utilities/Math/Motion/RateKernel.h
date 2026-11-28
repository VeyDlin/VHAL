#pragma once
#include <Utilities/Math/IQMath/IQ.h>


namespace Motion {


// Moves current one step toward target: by rise when the target is above, by fall when it is below, and onto the target when the
// target is within reach.
//
// Precondition: rise and fall are the step sizes of the step (slope times period), and the caller gives them not negative. A negative
// step would move the value away from the target. The rate limiter clamps its period to zero before it forms the steps. The comparisons
// and sums are those of T, so the step is the same for float, double and IQ<Q>. The rate limiter and the ramp of the field oriented
// control both use this function.
//
//   next = current + clamp(target - current, -fall, +rise)
template<RealType T>
constexpr T MoveToward(T current, T target, T rise, T fall) {
	T error = target - current;

	if (error > rise) {
		return current + rise;
	}
	if (error < -fall) {
		return current - fall;
	}
	return target;
}


}
