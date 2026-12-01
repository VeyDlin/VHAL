#pragma once
#include <Utilities/Math/Motion/ProfileMath.h>
#include <Utilities/Result/ResultStatus.h>
#include <concepts>


// A point-to-point quintic segment: the position, velocity and acceleration are given at both ends, and the segment is a polynomial of
// degree five in time. The number type is float or double. The segment has no option, so it is a plain class (the owner's
// configuration: no builder).
//
// The polynomial x(t) = c0 + c1 t + c2 t^2 + c3 t^3 + c4 t^4 + c5 t^5 is derived in the wiki (Splines.md) from the six boundary
// conditions with the duration T, the start x0, v0, a0 and the end x1, v1, a1:
//   c0 = x0,  c1 = v0,  c2 = a0 / 2,
//   c3 = (20 x1 - 20 x0 - (8 v1 + 12 v0) T - (3 a0 - a1) T^2) / (2 T^3),
//   c4 = (30 x0 - 30 x1 + (14 v1 + 16 v0) T + (3 a0 - 2 a1) T^2) / (2 T^4),
//   c5 = (12 x1 - 12 x0 - (6 v1 + 6 v0) T + (a1 - a0) T^2) / (2 T^5).
// The velocity and the acceleration are the first and second derivatives of this polynomial.
//
// The time is clamped to [0, T]: a time before the start is the start, and a time after the end is the end. The polynomial is not
// extrapolated. Before the first Plan, At returns the zero state.


namespace Robotics::Spline {


// The position, velocity and acceleration at one end of a segment.
template<std::floating_point T>
struct BoundaryState {
	T position{};
	T velocity{};
	T acceleration{};
};


template<std::floating_point T>
class QuinticSegment {
public:
	using Real = T;


private:
	T coefficients[6]{};
	T duration{};
	BoundaryState<T> startState{};
	BoundaryState<T> endState{};
	bool planned = false;


public:
	// Plans the segment from start to end in duration seconds. A duration that is not positive is refused with invalidParameter, and
	// the previous plan is kept.
	ResultStatus Plan(BoundaryState<T> start, BoundaryState<T> end, T time) {
		if (!(time > T(0))) {
			return ResultStatus::invalidParameter;
		}

		const T t = time;
		const T t2 = t * t;
		const T t3 = t2 * t;
		const T t4 = t3 * t;
		const T t5 = t4 * t;

		coefficients[0] = start.position;
		coefficients[1] = start.velocity;
		coefficients[2] = start.acceleration / T(2);
		coefficients[3] = (T(20) * end.position - T(20) * start.position - (T(8) * end.velocity + T(12) * start.velocity) * t
			- (T(3) * start.acceleration - end.acceleration) * t2) / (T(2) * t3);
		coefficients[4] = (T(30) * start.position - T(30) * end.position + (T(14) * end.velocity + T(16) * start.velocity) * t
			+ (T(3) * start.acceleration - T(2) * end.acceleration) * t2) / (T(2) * t4);
		coefficients[5] = (T(12) * end.position - T(12) * start.position - (T(6) * end.velocity + T(6) * start.velocity) * t
			+ (end.acceleration - start.acceleration) * t2) / (T(2) * t5);

		duration = t;
		startState = start;
		endState = end;
		planned = true;
		return ResultStatus::ok;
	}


	// The position, velocity and acceleration at a time from the start of the segment, clamped to [0, duration].
	Motion::ProfileState<T> At(T time) const {
		if (!planned) {
			return Motion::ProfileState<T>{};
		}

		if (time <= T(0)) {
			return Motion::ProfileState<T>{startState.position, startState.velocity, startState.acceleration};
		}

		if (time >= duration) {
			return Motion::ProfileState<T>{endState.position, endState.velocity, endState.acceleration};
		}

		const T c0 = coefficients[0];
		const T c1 = coefficients[1];
		const T c2 = coefficients[2];
		const T c3 = coefficients[3];
		const T c4 = coefficients[4];
		const T c5 = coefficients[5];

		Motion::ProfileState<T> state{};
		state.position = c0 + time * (c1 + time * (c2 + time * (c3 + time * (c4 + time * c5))));
		state.velocity = c1 + time * (T(2) * c2 + time * (T(3) * c3 + time * (T(4) * c4 + time * T(5) * c5)));
		state.acceleration = T(2) * c2 + time * (T(6) * c3 + time * (T(12) * c4 + time * T(20) * c5));
		return state;
	}
};


}
