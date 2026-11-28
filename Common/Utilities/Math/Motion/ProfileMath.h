#pragma once
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/NumberRange.h>
#include <array>
#include <cmath>
#include <concepts>
#include <cstddef>


namespace Motion {


// The state of a profile at one time, relative to its start: the distance covered, the velocity and the acceleration.
template<RealType T>
struct ProfileState {
	T position{};
	T velocity{};
	T acceleration{};
};


// The real value of T for the planning formulas: a float for an IQ, the type itself for float and double.
template<RealType T>
constexpr SetupReal<T> ToSetup(T value) {
	if constexpr (IQType<T>) {
		return value.ToFloat();
	} else {
		return static_cast<SetupReal<T>>(value);
	}
}


// A planned value of the setup type, stored as T. The value saturates at the range of T, as RealFrom does.
template<RealType T>
constexpr T FromSetup(SetupReal<T> value) {
	return RealFrom<T>(value);
}


// Advances a state by duration seconds under a constant jerk. The jerk is the rate of change of the acceleration, and the formulas
// are the integrals of the constant-jerk segment: a = a0 + j t, v = v0 + a0 t + j t^2 / 2, x = x0 + v0 t + a0 t^2 / 2 + j t^3 / 6.
template<RealType T>
constexpr ProfileState<T> AdvanceConstantJerk(ProfileState<T> state, T jerk, T duration) {
	ProfileState<T> next;
	T squared = duration * duration;

	next.position = state.position + state.velocity * duration + state.acceleration * squared / 2 + jerk * squared * duration / 6;
	next.velocity = state.velocity + state.acceleration * duration + jerk * squared / 2;
	next.acceleration = state.acceleration + jerk * duration;
	return next;
}


// The times of the rest-to-rest S-curve: the jerk segments have the same length jerkTime, the holds (at the acceleration limit or at
// zero, for a reduced case) have holdTime, and the cruise has cruiseTime.
template<std::floating_point R>
struct SCurveTimes {
	R jerkTime{};
	R holdTime{};
	R cruiseTime{};
};


// The times of the rest-to-rest trapezoid: the accelerate and the cruise, and the peak velocity.
template<std::floating_point R>
struct TrapezoidTimes {
	R accelerateTime{};
	R cruiseTime{};
	R peak{};
};


// The rest-to-rest trapezoid for a distance D > 0, a velocity limit v and an acceleration limit a. Source: Biagiotti and Melchiorri,
// Trajectory Planning for Automatic Machines and Robots, Springer, 2008. The ramp distance is v^2 / (2 a); a distance under
// twice the ramp has no cruise and a triangular velocity with peak sqrt(a D).
template<std::floating_point R>
constexpr TrapezoidTimes<R> PlanTrapezoid(R distance, R velocity, R acceleration) {
	TrapezoidTimes<R> times;
	R rampDistance = velocity * velocity / (2 * acceleration);

	if (distance >= 2 * rampDistance) {
		times.accelerateTime = velocity / acceleration;
		times.cruiseTime = (distance - 2 * rampDistance) / velocity;
		times.peak = velocity;
	} else {
		times.peak = std::sqrt(acceleration * distance);
		times.accelerateTime = times.peak / acceleration;
		times.cruiseTime = 0;
	}
	return times;
}


// The rest-to-rest seven-segment S-curve for a distance D > 0, with the velocity limit v, the acceleration limit a and the jerk limit j.
// The segments are jerk +j for tJ, hold for tA, jerk -j for tJ, cruise for tV, jerk -j for tJ, hold for tA, jerk +j for tJ.
// The four cases are listed on the SCurveProfile wiki page: the full case reaches the velocity and the acceleration;
// the velocity-limited case reaches the velocity and not the acceleration; the no-cruise cases reach the peak without a cruise, with the
// acceleration reached or not. Sources: Lambrechts, Boerlage and Steinbuch, Trajectory planning and feedforward design for
// electromechanical motion systems, Control Engineering Practice 13(2), 2005; Biagiotti and Melchiorri, Trajectory Planning for Automatic Machines and Robots,
// Springer, 2008.
//
// The planning runs in the setup type, so the cube root and the square roots are the float ones for every IQ.
template<std::floating_point R>
constexpr SCurveTimes<R> PlanSCurve(R distance, R velocity, R acceleration, R jerk) {
	SCurveTimes<R> times;
	R accelerationReached = acceleration * acceleration / jerk;
	R jerkTimeFull = acceleration / jerk;

	if (velocity >= accelerationReached && distance >= velocity * (velocity / acceleration + jerkTimeFull)) {
		times.jerkTime = jerkTimeFull;
		times.holdTime = velocity / acceleration - jerkTimeFull;
		times.cruiseTime = distance / velocity - (times.holdTime + 2 * times.jerkTime);
		return times;
	}

	if (velocity < accelerationReached && distance >= 2 * velocity * std::sqrt(velocity / jerk)) {
		times.jerkTime = std::sqrt(velocity / jerk);
		times.holdTime = 0;
		times.cruiseTime = distance / velocity - 2 * times.jerkTime;
		return times;
	}

	R peak = (acceleration / 2) * (std::sqrt(jerkTimeFull * jerkTimeFull + 4 * distance / acceleration) - jerkTimeFull);
	if (peak >= accelerationReached) {
		times.jerkTime = jerkTimeFull;
		times.holdTime = peak / acceleration - jerkTimeFull;
		times.cruiseTime = 0;
		return times;
	}

	times.jerkTime = std::cbrt(distance / (2 * jerk));
	times.holdTime = 0;
	times.cruiseTime = 0;
	return times;
}


// The jerk of a segment: the jerk limit times its sign (+1, 0 or -1).
template<RealType T>
constexpr T SignedJerk(T jerk, int sign) {
	if (sign > 0) {
		return jerk;
	}
	if (sign < 0) {
		return T(0) - jerk;
	}
	return T(0);
}


// The state of the seven-segment S-curve after elapsed seconds from rest, for the times of PlanSCurve (stored as T) and the jerk limit
// of the plan. The walk takes the segments in order, so the cost is at most seven segment updates.
template<RealType T>
constexpr ProfileState<T> SCurveAt(T elapsed, T jerk, T jerkTime, T holdTime, T cruiseTime) {
	const std::array<T, 7> duration = { jerkTime, holdTime, jerkTime, cruiseTime, jerkTime, holdTime, jerkTime };
	const std::array<int, 7> sign = { 1, 0, -1, 0, -1, 0, 1 };

	ProfileState<T> state;
	T remaining = elapsed;
	for (std::size_t index = 0; index < 7; ++index) {
		T segmentJerk = SignedJerk<T>(jerk, sign[index]);
		if (remaining <= duration[index]) {
			return AdvanceConstantJerk<T>(state, segmentJerk, remaining);
		}
		state = AdvanceConstantJerk<T>(state, segmentJerk, duration[index]);
		remaining = remaining - duration[index];
	}
	return state;
}


}
