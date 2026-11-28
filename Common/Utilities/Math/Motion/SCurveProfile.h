#pragma once
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/Motion/ProfileBuilder.h>
#include <Utilities/Math/Motion/ProfileMath.h>
#include <Utilities/Math/NumberRange.h>
#include <Utilities/Result/ResultStatus.h>


namespace Motion {


// A rest-to-rest seven-segment S-curve with a velocity, an acceleration and a jerk limit. The acceleration rises and falls at the jerk
// limit, so the jerk is bounded at every tick; the reduced cases (no cruise, no hold, or neither) follow PlanSCurve in ProfileMath.h.
// The configuration is a captureless lambda that returns a ProfileBuilder with Velocity, Acceleration and Jerk, and no Retarget.
//
//   using Move = Motion::SCurveProfile<+[] {
//       return Motion::ProfileBuilder<float>().Velocity(2.0f).Acceleration(4.0f).Jerk(20.0f);
//   }>;
//
// The state of the move is the walk over the seven segments at the clock. The clock sums the periods, so its rounding grows with the
// number of steps; Position() is the target once the move is done. Plan(from, to) sets the move; Step(period) advances the clock.
// SetJerkLimit, SetVelocityLimit and SetAccelerationLimit take effect at the next Plan.
template<auto Make>
requires ProfileBuilderType<decltype(Make())>
class SCurveProfile {
public:
	using Real = typename decltype(Make())::Real;

	struct PhaseTimes {
		Real jerk{};
		Real hold{};
		Real cruise{};
	};


private:
	static constexpr decltype(Make()) config = Make();
	static constexpr double planNeed = PlanLimitNeed(
		LimitValue<Real>(config.VelocityLimit()),
		LimitValue<Real>(config.AccelerationLimit()),
		LimitValue<Real>(config.JerkLimit()));

	static_assert(config.HasVelocity(), "SCurveProfile: the velocity limit is not set (call Velocity)");
	static_assert(config.HasAcceleration(), "SCurveProfile: the acceleration limit is not set (call Acceleration)");
	static_assert(config.HasJerk(), "SCurveProfile: the jerk limit is not set (call Jerk)");
	static_assert(!config.Retargets(), "SCurveProfile: Retarget is set: use OnlineTrajectory, or Profile, which selects the class");
	static_assert(Real(0) < config.VelocityLimit(), "SCurveProfile: the velocity limit must be positive");
	static_assert(Real(0) < config.AccelerationLimit(), "SCurveProfile: the acceleration limit must be positive");
	static_assert(Real(0) < config.JerkLimit(), "SCurveProfile: the jerk limit must be positive");
	static_assert(
		RangeAtLeast<Real, planNeed>,
		"SCurveProfile: a limit, a square or a ratio of the limits is out of range of the number type (the planning is in that type)");

	Real velocityLimit = config.VelocityLimit();
	Real accelerationLimit = config.AccelerationLimit();
	Real jerkLimit = config.JerkLimit();
	Real planJerk{};
	Real origin{};
	Real distance{};
	Real direction = Real(1);
	Real jerkTime{};
	Real holdTime{};
	Real cruiseTime{};
	Real elapsed{};


public:
	// Plans the rest-to-rest move from `from` to `to` and starts the clock at zero. With a non-positive limit the plan is empty: the
	// profile is done at once and stays at `from`. A distance, or an intermediate of the plan, that is out of range of the number type
	// gives ResultStatus::outOfRange, and the profile is left empty.
	ResultStatus Plan(Real from, Real to) {
		Real difference = to - from;
		origin = from;
		direction = difference < Real(0) ? Real(-1) : Real(1);
		elapsed = Real(0);
		distance = Real(0);
		jerkTime = Real(0);
		holdTime = Real(0);
		cruiseTime = Real(0);
		planJerk = jerkLimit;

		if (!PlanFits<Real>(difference)) {
			return ResultStatus::outOfRange;
		}
		Real magnitude = direction * difference;
		if (!(Real(0) < velocityLimit) || !(Real(0) < accelerationLimit) || !(Real(0) < jerkLimit) || !(Real(0) < magnitude)) {
			return ResultStatus::ok;
		}

		SCurveTimes<Real> times = PlanSCurve<Real>(magnitude, velocityLimit, accelerationLimit, jerkLimit);
		if (!times.fits) {
			return ResultStatus::outOfRange;
		}

		distance = magnitude;
		jerkTime = times.jerkTime;
		holdTime = times.holdTime;
		cruiseTime = times.cruiseTime;
		return ResultStatus::ok;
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


	// The duration of the move: four jerk segments, two holds and the cruise.
	Real Duration() const {
		return jerkTime * 4 + holdTime * 2 + cruiseTime;
	}


	// The durations of the segments of the planned move, in seconds: the jerk segments (each of them), the holds (each of them) and the
	// cruise.
	PhaseTimes Phases() const {
		PhaseTimes times;
		times.jerk = jerkTime;
		times.hold = holdTime;
		times.cruise = cruiseTime;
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


	// Sets the jerk limit of the next Plan.
	void SetJerkLimit(Real limit) {
		jerkLimit = limit;
	}


private:
	ProfileState<Real> Evaluate() const {
		if (Done()) {
			ProfileState<Real> state;
			state.position = distance;
			return state;
		}
		return SCurveAt<Real>(elapsed, planJerk, jerkTime, holdTime, cruiseTime);
	}
};


}
