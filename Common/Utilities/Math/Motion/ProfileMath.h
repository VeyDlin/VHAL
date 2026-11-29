#pragma once
#include <Utilities/DataTypes.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/IQMath/IQSqrt.h>
#include <Utilities/Math/NumberRange.h>
#include <Utilities/Math/SquareRoot.h>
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


// The square root of a planning value: SquareRoot for float and double, which sets no errno. SquareRoot is not constexpr, so a
// float planner is not a constant expression.
template<std::floating_point R>
R PlanSqrt(R value) {
	return SquareRoot(value);
}


// The square root of a planning value in IQ: the fixed-point root of IQSqrt.h.
template<IQType R>
constexpr R PlanSqrt(R value) {
	return ::sqrt(value);
}


// The cube root of a planning value: the standard one for float and double.
template<std::floating_point R>
constexpr R PlanCbrt(R value) {
	return std::cbrt(value);
}


// The cube root of a non-negative IQ value by Newton's steps on y^3 = x, y <- (2 y + x / y^2) / 3. The start is the power of two 2^e
// with 2^(3e) >= x, so the root is at most the start and the steps decrease to it. The step count is fixed: from a start below twice
// the root, six steps leave the error at the rounding of the last step.
template<IQType R>
constexpr R PlanCbrt(R value) {
	if (value.raw <= 0) {
		return R::FromRaw(0);
	}

	// The bit length of the raw value: value < 2^(bits - q) in units, so the smallest e with 3e >= bits - q gives 2^(3e) >= value.
	int bits = 0;
	for (int32 rest = value.raw; rest > 0; rest = rest >> 1) {
		++bits;
	}
	int need = bits - R::q;
	int e = need >= 0 ? (need + 2) / 3 : -((-need) / 3);

	R root = R::FromRaw(int32(1) << (R::q + e));
	for (int step = 0; step < 6; ++step) {
		root = (root + root + value / (root * root)) / 3;
	}
	return root;
}


// True when a planning value is in the range of R. A float or double is not checked: its overflow is an infinity, which the planning
// does not test for. An IQ value at one of its saturation limits is out of range, because every operation of IQ saturates there.
template<RealType R>
constexpr bool PlanFits(R value) {
	if constexpr (IQType<R>) {
		return value.raw != IQDetail::maxRaw && value.raw != IQDetail::minRaw;
	} else {
		return true;
	}
}


// The planning values of one plan, checked as they are made. Keep returns the value and clears ok when the value is out of range, so a
// plan with one out-of-range intermediate is refused as a whole.
template<RealType R>
class PlanCheck {
public:
	bool ok = true;


	constexpr R Keep(R value) {
		if (!PlanFits<R>(value)) {
			ok = false;
		}
		return value;
	}
};


// The times of the rest-to-rest S-curve: the jerk segments have the same length jerkTime, the holds (at the acceleration limit or at
// zero, for a reduced case) have holdTime, and the cruise has cruiseTime. fits is false when an intermediate of the plan is out of
// range (IQ only); the times are then not valid.
template<RealType R>
struct SCurveTimes {
	R jerkTime{};
	R holdTime{};
	R cruiseTime{};
	bool fits = true;
};


// The times of the rest-to-rest trapezoid: the accelerate and the cruise, and the peak velocity. fits is as in SCurveTimes.
template<RealType R>
struct TrapezoidTimes {
	R accelerateTime{};
	R cruiseTime{};
	R peak{};
	bool fits = true;
};


// The rest-to-rest trapezoid for a distance D > 0, a velocity limit v and an acceleration limit a. Source: Biagiotti and Melchiorri,
// Trajectory Planning for Automatic Machines and Robots, Springer, 2008. The ramp distance is v^2 / (2 a); a distance under
// twice the ramp has no cruise and a triangular velocity with peak sqrt(a D).
template<RealType R>
constexpr TrapezoidTimes<R> PlanTrapezoid(R distance, R velocity, R acceleration) {
	TrapezoidTimes<R> times;
	PlanCheck<R> check;
	R rampDistance = check.Keep(check.Keep(velocity * velocity) / check.Keep(2 * acceleration));
	R rampTwice = check.Keep(2 * rampDistance);

	if (distance >= rampTwice) {
		times.accelerateTime = check.Keep(velocity / acceleration);
		times.cruiseTime = check.Keep(check.Keep(distance - rampTwice) / velocity);
		times.peak = velocity;
	} else {
		times.peak = PlanSqrt<R>(check.Keep(acceleration * distance));
		times.accelerateTime = check.Keep(times.peak / acceleration);
		times.cruiseTime = R(0);
	}
	times.fits = check.ok;
	return times;
}


// The rest-to-rest seven-segment S-curve for a distance D > 0, with the velocity limit v, the acceleration limit a and the jerk limit j.
// The segments are jerk +j for tJ, hold for tA, jerk -j for tJ, cruise for tV, jerk -j for tJ, hold for tA, jerk +j for tJ.
// The four cases are listed on the SCurveProfile wiki page: the full case reaches the velocity and the acceleration;
// the velocity-limited case reaches the velocity and not the acceleration; the no-cruise cases reach the peak without a cruise, with the
// acceleration reached or not. The peak of the no-cruise case is a/2 (sqrt(tJ^2 + 4 D / a) - tJ), written as
// 2 D / (sqrt(tJ^2 + 4 D / a) + tJ), which has no subtraction of close values.
// Sources: Lambrechts, Boerlage and Steinbuch, Trajectory planning and feedforward design
// for electromechanical motion systems, Control Engineering Practice 13(2), 2005; Biagiotti and Melchiorri, Trajectory Planning for
// Automatic Machines and Robots, Springer, 2008.
//
// The planning runs in the type R: SquareRoot and the standard cube root for float and double, and IQ's own square root and cube root for an IQ.
template<RealType R>
constexpr SCurveTimes<R> PlanSCurve(R distance, R velocity, R acceleration, R jerk) {
	SCurveTimes<R> times;
	PlanCheck<R> check;
	R accelerationReached = check.Keep(check.Keep(acceleration * acceleration) / jerk);
	R jerkTimeFull = check.Keep(acceleration / jerk);
	R velocityOverAcceleration = check.Keep(velocity / acceleration);

	if (velocity >= accelerationReached && distance >= check.Keep(velocity * check.Keep(velocityOverAcceleration + jerkTimeFull))) {
		times.jerkTime = jerkTimeFull;
		times.holdTime = check.Keep(velocityOverAcceleration - jerkTimeFull);
		times.cruiseTime = check.Keep(check.Keep(distance / velocity) - check.Keep(times.holdTime + check.Keep(2 * times.jerkTime)));
		times.fits = check.ok;
		return times;
	}

	R rootTime = PlanSqrt<R>(check.Keep(velocity / jerk));
	if (velocity < accelerationReached && distance >= check.Keep(check.Keep(2 * velocity) * rootTime)) {
		times.jerkTime = rootTime;
		times.holdTime = R(0);
		times.cruiseTime = check.Keep(check.Keep(distance / velocity) - check.Keep(2 * times.jerkTime));
		times.fits = check.ok;
		return times;
	}

	R root = PlanSqrt<R>(check.Keep(check.Keep(jerkTimeFull * jerkTimeFull) + check.Keep(check.Keep(4 * distance) / acceleration)));
	R peak = check.Keep(check.Keep(2 * distance) / check.Keep(root + jerkTimeFull));
	if (peak >= accelerationReached) {
		times.jerkTime = jerkTimeFull;
		times.holdTime = check.Keep(check.Keep(peak / acceleration) - jerkTimeFull);
		times.cruiseTime = R(0);
		times.fits = check.ok;
		return times;
	}

	times.jerkTime = PlanCbrt<R>(check.Keep(distance / check.Keep(2 * jerk)));
	times.holdTime = R(0);
	times.cruiseTime = R(0);
	times.fits = check.ok;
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


// The state of the seven-segment S-curve after elapsed seconds from rest, for the times of PlanSCurve and the jerk limit of the plan.
// The walk takes the segments in order, so the cost is at most seven segment updates.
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


// A limit as a double, for the compile-time checks of a configuration. The raw value of an IQ is divided by its scale in double, which
// is exact.
template<RealType T>
constexpr double LimitValue(T value) {
	if constexpr (IQType<T>) {
		return static_cast<double>(value.raw) / static_cast<double>(T::one);
	} else {
		return static_cast<double>(value);
	}
}


// The larger of two values.
constexpr double Larger(double first, double second) {
	return second > first ? second : first;
}


// The quotient for a limit need: zero when the divisor is zero (a limit that is not set), so its quantities are left out.
constexpr double Quotient(double numerator, double divisor) {
	return divisor > 0.0 ? numerator / divisor : 0.0;
}


// The largest magnitude of the quantities that the planning forms from the limits alone: the limits, their doubles and squares, and the
// ratios and the thresholds that they give. The builder's limits are checked against it at compile time, so that a configured profile
// fits its number type; a run-time limit or distance is checked when it is planned. A limit that is not set is zero.
constexpr double PlanLimitNeed(double velocity, double acceleration, double jerk) {
	double need = Larger(velocity, acceleration);
	need = Larger(need, jerk);
	need = Larger(need, 2.0 * velocity);
	need = Larger(need, 2.0 * jerk);
	need = Larger(need, velocity * velocity);
	need = Larger(need, acceleration * acceleration);
	need = Larger(need, Quotient(velocity * velocity, acceleration));
	need = Larger(need, Quotient(velocity, acceleration));
	need = Larger(need, Quotient(velocity, jerk));
	need = Larger(need, Quotient(acceleration, jerk));
	need = Larger(need, Quotient(acceleration * acceleration, jerk));
	need = Larger(need, velocity * (Quotient(velocity, acceleration) + Quotient(acceleration, jerk)));
	// The velocity threshold 2 v sqrt(v / j) is at most v (1 + v / j), since sqrt(q) <= (1 + q) / 2 for q >= 0.
	need = Larger(need, velocity * (1.0 + Quotient(velocity, jerk)));
	return need;
}


}
