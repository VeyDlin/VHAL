#pragma once
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/Motion/ProfileBuilder.h>
#include <Utilities/Math/Motion/ProfileMath.h>


namespace Motion {


// A rest-to-rest trapezoidal profile with a velocity limit and an acceleration limit, and no jerk limit: the velocity changes at a
// constant acceleration in the accelerate and the decelerate phases, and at a constant velocity in the cruise. The configuration is
// a captureless lambda that returns a ProfileBuilder with Velocity and Acceleration, and no Jerk or Retarget.
//
// Plan(from, to) sets the move; Step(period) advances the clock; Position, Velocity and Acceleration evaluate the state at the clock.
// The state is the closed form of the phase at the clock. The clock sums the periods, so its rounding grows with the number of
// steps; Position() is the target once the move is done.
//
// The limits of the planning are the setters' values at the time of Plan; a later setter takes effect at the next Plan.
template<auto Make>
requires ProfileBuilderType<decltype(Make())>
class TrapezoidalProfile {
public:
	using Real = typename decltype(Make())::Real;

	struct PhaseTimes {
		Real accelerate{};
		Real cruise{};
		Real decelerate{};
	};


private:
	static constexpr decltype(Make()) config = Make();

	static_assert(config.HasVelocity(), "TrapezoidalProfile: the velocity limit is not set (call Velocity)");
	static_assert(config.HasAcceleration(), "TrapezoidalProfile: the acceleration limit is not set (call Acceleration)");
	static_assert(!config.HasJerk(), "TrapezoidalProfile: a jerk limit is set: use SCurveProfile, or Profile, which selects the class");
	static_assert(!config.Retargets(), "TrapezoidalProfile: Retarget is set: use OnlineTrajectory, or Profile, which selects the class");
	static_assert(Real(0) < config.VelocityLimit(), "TrapezoidalProfile: the velocity limit must be positive");
	static_assert(Real(0) < config.AccelerationLimit(), "TrapezoidalProfile: the acceleration limit must be positive");

	Real velocityLimit = config.VelocityLimit();
	Real accelerationLimit = config.AccelerationLimit();
	Real planAcceleration{};
	Real origin{};
	Real distance{};
	Real direction = Real(1);
	Real peak{};
	Real accelerateTime{};
	Real cruiseTime{};
	Real elapsed{};


public:
	// Plans the rest-to-rest move from `from` to `to` and starts the clock at zero. With a non-positive limit the plan is empty: the
	// profile is done at once and stays at `from`.
	void Plan(Real from, Real to) {
		Real difference = to - from;
		origin = from;
		direction = difference < Real(0) ? Real(-1) : Real(1);
		elapsed = Real(0);
		distance = Real(0);
		peak = Real(0);
		accelerateTime = Real(0);
		cruiseTime = Real(0);
		planAcceleration = accelerationLimit;

		Real magnitude = direction * difference;
		if (!(Real(0) < velocityLimit) || !(Real(0) < accelerationLimit) || !(Real(0) < magnitude)) {
			return;
		}

		TrapezoidTimes<SetupReal<Real>> times = PlanTrapezoid<SetupReal<Real>>(
			ToSetup<Real>(magnitude),
			ToSetup<Real>(velocityLimit),
			ToSetup<Real>(accelerationLimit));

		distance = magnitude;
		accelerateTime = FromSetup<Real>(times.accelerateTime);
		cruiseTime = FromSetup<Real>(times.cruiseTime);
		peak = FromSetup<Real>(times.peak);
	}


	// Advances the clock by period seconds. A done profile stays done.
	void Step(Real period) {
		if (!Done()) {
			elapsed = elapsed + period;
		}
	}


	Real Position() const {
		return origin + direction * Evaluate().position;
	}


	Real Velocity() const {
		return direction * Evaluate().velocity;
	}


	Real Acceleration() const {
		return direction * Evaluate().acceleration;
	}


	// True once the clock has reached the end of the move.
	bool Done() const {
		return !(elapsed < Duration());
	}


	// The duration of the move: accelerate, cruise and decelerate.
	Real Duration() const {
		return accelerateTime + accelerateTime + cruiseTime;
	}


	// The durations of the phases of the planned move, in seconds.
	PhaseTimes Phases() const {
		PhaseTimes times;
		times.accelerate = accelerateTime;
		times.cruise = cruiseTime;
		times.decelerate = accelerateTime;
		return times;
	}


	// Sets the velocity limit of the next Plan.
	void SetVelocityLimit(Real limit) {
		velocityLimit = limit;
	}


	// Sets the acceleration limit of the next Plan.
	void SetAccelerationLimit(Real limit) {
		accelerationLimit = limit;
	}


private:
	// The state of the move at the clock, in the direction of the move: the distance covered from the start, the speed and the
	// acceleration.
	ProfileState<Real> Evaluate() const {
		ProfileState<Real> state;
		if (Done()) {
			state.position = distance;
			return state;
		}

		if (elapsed < accelerateTime) {
			state.position = planAcceleration * elapsed * elapsed / 2;
			state.velocity = planAcceleration * elapsed;
			state.acceleration = planAcceleration;
		} else if (elapsed < accelerateTime + cruiseTime) {
			state.position = planAcceleration * accelerateTime * accelerateTime / 2 + peak * (elapsed - accelerateTime);
			state.velocity = peak;
		} else {
			Real remaining = Duration() - elapsed;
			state.position = distance - planAcceleration * remaining * remaining / 2;
			state.velocity = planAcceleration * remaining;
			state.acceleration = Real(0) - planAcceleration;
		}
		return state;
	}
};


}
