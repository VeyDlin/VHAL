#pragma once
#include <Utilities/DataTypes.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/Motion/ProfileBuilder.h>
#include <Utilities/Math/Motion/ProfileMath.h>
#include <Utilities/Math/NumberRange.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>


namespace Motion {


// A third-order online trajectory for one axis, with a velocity, an acceleration and a jerk limit. The target may change at any tick:
// SetTarget plans from the state the profile is in at that tick. The plan is "brake, then move", which is not time-optimal:
//
//   1. zero the acceleration (a jerk of -sign(a) j for |a| / j);
//   2. brake to rest from the velocity of step 1, with zero acceleration at the start and the end (the stop of the velocity);
//   3. move from rest to the target with the seven-segment S-curve of SCurveProfile.
//
// A plan has at most eleven segments: one of step 1, three of step 2 and seven of step 3. Each segment is a duration and the sign of
// its jerk, so the state at the clock is the walk over the segments from the state at the start of the plan. The limits hold at every
// tick, because the state at the start of a plan is on a trajectory that respects them, and each segment respects them.
//
// A call of SetTarget with the target the profile already has keeps the plan. A call with a non-positive limit does nothing: the
// limits must be positive for the plan to exist. The limit setters take effect at the next SetTarget. A plan starts from the state the
// profile is in, so a start state outside a lowered limit is not brought inside it until the brake of the plan has ended.
//
// An intermediate of a plan that is out of range of the number type (IQ) gives ResultStatus::outOfRange, and the plan stays as it was.
//
// The source of the S-curve part is listed on the SCurveProfile wiki page; the brake is the half of the same seven-segment shape.
template<auto Make>
requires ProfileBuilderType<decltype(Make())>
class OnlineTrajectory {
public:
	using Real = typename decltype(Make())::Real;


private:
	static constexpr std::size_t segmentCount = 11;
	static constexpr decltype(Make()) config = Make();
	static constexpr double planNeed = PlanLimitNeed(
		LimitValue<Real>(config.VelocityLimit()),
		LimitValue<Real>(config.AccelerationLimit()),
		LimitValue<Real>(config.JerkLimit()));

	static_assert(config.HasVelocity(), "OnlineTrajectory: the velocity limit is not set (call Velocity)");
	static_assert(config.HasAcceleration(), "OnlineTrajectory: the acceleration limit is not set (call Acceleration)");
	static_assert(config.HasJerk(), "OnlineTrajectory: the jerk limit is not set (call Jerk)");
	static_assert(Real(0) < config.VelocityLimit(), "OnlineTrajectory: the velocity limit must be positive");
	static_assert(Real(0) < config.AccelerationLimit(), "OnlineTrajectory: the acceleration limit must be positive");
	static_assert(Real(0) < config.JerkLimit(), "OnlineTrajectory: the jerk limit must be positive");
	static_assert(
		RangeAtLeast<Real, planNeed>,
		"OnlineTrajectory: a limit, a square or a ratio of the limits is out of range of the number type (the planning is in that type)");

	Real velocityLimit = config.VelocityLimit();
	Real accelerationLimit = config.AccelerationLimit();
	Real jerkLimit = config.JerkLimit();
	Real planJerk{};
	ProfileState<Real> start{};
	Real target{};
	Real elapsed{};
	Real total{};
	std::array<Real, segmentCount> segmentTime{};
	std::array<int8, segmentCount> segmentSign{};


public:
	// Sets the state at rest at position, with no motion planned.
	void Reset(Real position) {
		start.position = position;
		start.velocity = Real(0);
		start.acceleration = Real(0);
		target = position;
		elapsed = Real(0);
		total = Real(0);
		for (std::size_t index = 0; index < segmentCount; ++index) {
			segmentTime[index] = Real(0);
			segmentSign[index] = 0;
		}
	}


	// Plans a move to next from the state the profile is in now. A call with the target the profile already has keeps the plan.
	ResultStatus SetTarget(Real next) {
		if (next == target || !LimitsValid()) {
			return ResultStatus::ok;
		}

		ProfileState<Real> from = StateNow();
		std::array<Real, segmentCount> times{};
		std::array<int8, segmentCount> signs{};
		Real duration{};
		ResultStatus status = Replan(from, next, times, signs, duration);
		if (status != ResultStatus::ok) {
			return status;
		}

		start = from;
		target = next;
		elapsed = Real(0);
		planJerk = jerkLimit;
		segmentTime = times;
		segmentSign = signs;
		total = duration;
		return ResultStatus::ok;
	}


	// Advances the clock by period seconds. A profile at its target stays there.
	void Step(Real period) {
		if (!Done()) {
			elapsed = elapsed + period;
		}
	}


	Real Position() const {
		return StateNow().position;
	}


	Real Velocity() const {
		return StateNow().velocity;
	}


	Real Acceleration() const {
		return StateNow().acceleration;
	}


	// True once the plan has ended, which is at the target, at rest.
	bool Done() const {
		return !(elapsed < total);
	}


	// Sets the velocity limit of the next SetTarget.
	void SetVelocityLimit(Real limit) {
		velocityLimit = limit;
	}


	// Sets the acceleration limit of the next SetTarget.
	void SetAccelerationLimit(Real limit) {
		accelerationLimit = limit;
	}


	// Sets the jerk limit of the next SetTarget.
	void SetJerkLimit(Real limit) {
		jerkLimit = limit;
	}


private:
	bool LimitsValid() const {
		return Real(0) < velocityLimit && Real(0) < accelerationLimit && Real(0) < jerkLimit;
	}


	// The state at the clock: the walk over the segments from the start of the plan. At the end of the plan it is the target, at rest.
	ProfileState<Real> StateNow() const {
		ProfileState<Real> state;
		if (Done()) {
			state.position = target;
			return state;
		}

		ProfileState<Real> walked = start;
		Real remaining = elapsed;
		for (std::size_t index = 0; index < segmentCount; ++index) {
			Real segmentJerk = SignedJerk<Real>(planJerk, segmentSign[index]);
			if (remaining <= segmentTime[index]) {
				return AdvanceConstantJerk<Real>(walked, segmentJerk, remaining);
			}
			walked = AdvanceConstantJerk<Real>(walked, segmentJerk, segmentTime[index]);
			remaining = remaining - segmentTime[index];
		}
		return walked;
	}


	// Builds the eleven segments from `from` to `to` with the current limits, into times, signs and duration. The plan is built in the
	// planning type: each intermediate is checked, and an out-of-range one gives ResultStatus::outOfRange without a result.
	ResultStatus Replan(
		ProfileState<Real> from,
		Real to,
		std::array<Real, segmentCount>& times,
		std::array<int8, segmentCount>& signs,
		Real& duration) const
	{
		PlanCheck<Real> check;
		Real jerk = jerkLimit;
		Real maxVelocity = velocityLimit;
		Real maxAcceleration = accelerationLimit;

		// Step 1: zero the acceleration. The jerk opposes the acceleration for |a| / j; the velocity and the position after it follow.
		Real zeroMagnitude = from.acceleration < Real(0) ? Real(0) - from.acceleration : from.acceleration;
		Real zeroTime = check.Keep(zeroMagnitude / jerk);
		int zeroSign = from.acceleration > Real(0) ? -1 : (from.acceleration < Real(0) ? 1 : 0);
		Real accelerationTime = check.Keep(from.acceleration * zeroTime);
		Real afterVelocity = check.Keep(from.velocity + accelerationTime / 2);
		Real afterPosition = check.Keep(
			check.Keep(from.position + check.Keep(from.velocity * zeroTime)) + check.Keep(accelerationTime * zeroTime) / 3);

		// Step 2: brake to rest from afterVelocity. The brake is the first half of the seven-segment shape, from rest to the velocity.
		Real speed = afterVelocity < Real(0) ? Real(0) - afterVelocity : afterVelocity;
		int brakeSign = afterVelocity > Real(0) ? -1 : (afterVelocity < Real(0) ? 1 : 0);
		Real brakeJerkTime = Real(0);
		Real brakeHoldTime = Real(0);
		Real brakeDistance = Real(0);
		if (speed >= check.Keep(check.Keep(maxAcceleration * maxAcceleration) / jerk)) {
			brakeJerkTime = check.Keep(maxAcceleration / jerk);
			brakeHoldTime = check.Keep(check.Keep(speed / maxAcceleration) - brakeJerkTime);
			brakeDistance = check.Keep(
				check.Keep(check.Keep(speed * speed) / check.Keep(2 * maxAcceleration)) + check.Keep(speed * brakeJerkTime) / 2);
		} else {
			brakeJerkTime = PlanSqrt<Real>(check.Keep(speed / jerk));
			brakeDistance = check.Keep(speed * brakeJerkTime);
		}
		Real restPosition = check.Keep(afterPosition - Real(brakeSign) * brakeDistance);

		// Step 3: move from rest at restPosition to the target with the S-curve.
		Real remaining = check.Keep(to - restPosition);
		int moveSign = remaining < Real(0) ? -1 : 1;
		Real distance = remaining < Real(0) ? Real(0) - remaining : remaining;
		if (!check.ok) {
			return ResultStatus::outOfRange;
		}
		SCurveTimes<Real> curve = PlanSCurve<Real>(distance, maxVelocity, maxAcceleration, jerk);
		if (!curve.fits) {
			return ResultStatus::outOfRange;
		}

		times[0] = zeroTime;
		signs[0] = static_cast<int8>(zeroSign);
		times[1] = brakeJerkTime;
		signs[1] = static_cast<int8>(brakeSign);
		times[2] = brakeHoldTime;
		signs[2] = 0;
		times[3] = brakeJerkTime;
		signs[3] = static_cast<int8>(-brakeSign);

		const std::array<Real, 7> moveTime = {
			curve.jerkTime, curve.holdTime, curve.jerkTime, curve.cruiseTime, curve.jerkTime, curve.holdTime, curve.jerkTime };
		const std::array<int, 7> moveDirection = { 1, 0, -1, 0, -1, 0, 1 };
		for (std::size_t index = 0; index < 7; ++index) {
			times[4 + index] = moveTime[index];
			signs[4 + index] = static_cast<int8>(moveDirection[index] * moveSign);
		}

		Real sum = Real(0);
		for (std::size_t index = 0; index < segmentCount; ++index) {
			sum = check.Keep(sum + times[index]);
		}
		duration = sum;
		return check.ok ? ResultStatus::ok : ResultStatus::outOfRange;
	}
};


}
