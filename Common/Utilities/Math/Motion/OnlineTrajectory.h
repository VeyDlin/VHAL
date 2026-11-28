#pragma once
#include <Utilities/DataTypes.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/Motion/ProfileBuilder.h>
#include <Utilities/Math/Motion/ProfileMath.h>
#include <array>
#include <cmath>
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
// limits must be positive for the plan to exist. The limit setters take effect at the next SetTarget, so a limit lowered at run time
// is not applied to a plan already running.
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

	static_assert(config.HasVelocity(), "OnlineTrajectory: the velocity limit is not set (call Velocity)");
	static_assert(config.HasAcceleration(), "OnlineTrajectory: the acceleration limit is not set (call Acceleration)");
	static_assert(config.HasJerk(), "OnlineTrajectory: the jerk limit is not set (call Jerk)");
	static_assert(Real(0) < config.VelocityLimit(), "OnlineTrajectory: the velocity limit must be positive");
	static_assert(Real(0) < config.AccelerationLimit(), "OnlineTrajectory: the acceleration limit must be positive");
	static_assert(Real(0) < config.JerkLimit(), "OnlineTrajectory: the jerk limit must be positive");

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
	void SetTarget(Real next) {
		if (next == target || !LimitsValid()) {
			return;
		}

		start = StateNow();
		target = next;
		elapsed = Real(0);
		Replan();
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


	// Builds the eleven segments from start to target with the current limits.
	void Replan() {
		using Setup = SetupReal<Real>;

		planJerk = jerkLimit;
		Setup jerk = ToSetup<Real>(jerkLimit);
		Setup maxVelocity = ToSetup<Real>(velocityLimit);
		Setup maxAcceleration = ToSetup<Real>(accelerationLimit);
		Setup position = ToSetup<Real>(start.position);
		Setup velocity = ToSetup<Real>(start.velocity);
		Setup acceleration = ToSetup<Real>(start.acceleration);

		// Step 1: zero the acceleration. The jerk opposes the acceleration for |a| / j; the velocity and the position after it follow.
		Setup zeroMagnitude = acceleration < Setup(0) ? Setup(0) - acceleration : acceleration;
		Setup zeroTime = zeroMagnitude / jerk;
		int zeroSign = acceleration > Setup(0) ? -1 : (acceleration < Setup(0) ? 1 : 0);
		Setup afterVelocity = velocity + acceleration * zeroTime / 2;
		Setup afterPosition = position + velocity * zeroTime + acceleration * zeroTime * zeroTime / 3;

		// Step 2: brake to rest from afterVelocity. The brake is the first half of the seven-segment shape, from rest to the velocity.
		Setup speed = afterVelocity < Setup(0) ? Setup(0) - afterVelocity : afterVelocity;
		int brakeSign = afterVelocity > Setup(0) ? -1 : (afterVelocity < Setup(0) ? 1 : 0);
		Setup brakeJerkTime = Setup(0);
		Setup brakeHoldTime = Setup(0);
		Setup brakeDistance = Setup(0);
		if (speed >= maxAcceleration * maxAcceleration / jerk) {
			brakeJerkTime = maxAcceleration / jerk;
			brakeHoldTime = speed / maxAcceleration - brakeJerkTime;
			brakeDistance = speed * speed / (2 * maxAcceleration) + speed * brakeJerkTime / 2;
		} else {
			brakeJerkTime = std::sqrt(speed / jerk);
			brakeDistance = speed * brakeJerkTime;
		}
		Setup restPosition = afterPosition - Setup(brakeSign) * brakeDistance;

		// Step 3: move from rest at restPosition to the target with the S-curve.
		Setup remaining = ToSetup<Real>(target) - restPosition;
		int moveSign = remaining < Setup(0) ? -1 : 1;
		Setup distance = remaining < Setup(0) ? Setup(0) - remaining : remaining;
		SCurveTimes<Setup> curve = PlanSCurve<Setup>(distance, maxVelocity, maxAcceleration, jerk);

		segmentTime[0] = FromSetup<Real>(zeroTime);
		segmentSign[0] = static_cast<int8>(zeroSign);
		segmentTime[1] = FromSetup<Real>(brakeJerkTime);
		segmentSign[1] = static_cast<int8>(brakeSign);
		segmentTime[2] = FromSetup<Real>(brakeHoldTime);
		segmentSign[2] = 0;
		segmentTime[3] = FromSetup<Real>(brakeJerkTime);
		segmentSign[3] = static_cast<int8>(-brakeSign);

		const Real jerkTime = FromSetup<Real>(curve.jerkTime);
		const Real holdTime = FromSetup<Real>(curve.holdTime);
		const Real cruiseTime = FromSetup<Real>(curve.cruiseTime);
		const std::array<Real, 7> moveTime = { jerkTime, holdTime, jerkTime, cruiseTime, jerkTime, holdTime, jerkTime };
		const std::array<int, 7> moveDirection = { 1, 0, -1, 0, -1, 0, 1 };
		for (std::size_t index = 0; index < 7; ++index) {
			segmentTime[4 + index] = moveTime[index];
			segmentSign[4 + index] = static_cast<int8>(moveDirection[index] * moveSign);
		}

		total = Real(0);
		for (std::size_t index = 0; index < segmentCount; ++index) {
			total = total + segmentTime[index];
		}
	}
};


}
