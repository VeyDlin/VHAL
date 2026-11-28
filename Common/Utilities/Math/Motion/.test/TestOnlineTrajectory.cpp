#include <Utilities/Math/Motion/OnlineTrajectory.h>
#include <VhalCheck.h>
#include <cmath>


// Host tests of the online trajectory: a move from rest, a target changed mid-motion (and back), a target changed at many ticks, the
// same target given at every tick, and the limits at every tick. Velocity and acceleration are continuous at a target change, because
// the plan starts from the state at the tick of the change.


namespace {


using Online = Motion::OnlineTrajectory<+[] {
	return Motion::ProfileBuilder<float>().Velocity(2.0f).Acceleration(4.0f).Jerk(20.0f);
}>;


const float velocityLimit = 2.0f;
const float accelerationLimit = 4.0f;
const float jerkLimit = 20.0f;
const float tick = 0.001f;


// One tick with the limits checked: the velocity, the acceleration, and the jerk as the first difference of the acceleration. Returns
// false when a limit is exceeded.
bool StepChecked(Online& profile, float& previousAcceleration) {
	const float eps = 1e-4f;
	// The jerk is the first difference of the acceleration divided by the tick. The clock is a float sum, and a float time up to the
	// longest run here (about 9 s, below 2^4 s) has a rounding of 2^-23 * 16, which moves the acceleration by jerk times that rounding.
	// The bound is that error over one tick, twice (both samples).
	const float jerkEps = 2.0f * jerkLimit * (1.1920929e-7f * 16.0f) / tick + 2.0f * accelerationLimit * 1.1920929e-7f / tick + 1e-4f;

	profile.Step(tick);
	float velocity = profile.Velocity();
	float acceleration = profile.Acceleration();
	float jerk = (acceleration - previousAcceleration) / tick;
	previousAcceleration = acceleration;

	bool held = std::fabs(velocity) <= velocityLimit + eps
		&& std::fabs(acceleration) <= accelerationLimit + eps
		&& std::fabs(jerk) <= jerkLimit + jerkEps;
	VHAL_CHECK(held);
	return held;
}


// Runs ticks ticks with the limits checked, and returns the number of ticks that failed.
int RunChecked(Online& profile, float& previousAcceleration, int ticks) {
	int failures = 0;
	for (int step = 0; step < ticks; ++step) {
		if (!StepChecked(profile, previousAcceleration)) {
			++failures;
		}
	}
	return failures;
}


// A move from rest to 1: the limits hold at every tick, and the profile ends at the target, at rest.
void CheckMoveFromRest() {
	Online profile;
	profile.Reset(0.0f);
	profile.SetTarget(1.0f);

	float previous = 0.0f;
	int failures = RunChecked(profile, previous, 3000);
	VHAL_CHECK_EQ(failures, 0);
	VHAL_CHECK(profile.Done());
	VHAL_CHECK_NEAR(profile.Position(), 1.0, 1e-4);
	VHAL_CHECK_NEAR(profile.Velocity(), 0.0, 1e-4);
}


// A target changed mid-motion: at the change, the velocity and the acceleration are the ones of the tick before it (no jump), the
// limits hold through the new plan, and the profile ends at the new target.
void CheckTargetChangedMidMotion() {
	Online profile;
	profile.Reset(0.0f);
	profile.SetTarget(10.0f);

	float previous = 0.0f;
	RunChecked(profile, previous, 1500);
	float velocityBefore = profile.Velocity();
	float accelerationBefore = profile.Acceleration();

	profile.SetTarget(-5.0f);
	VHAL_CHECK_NEAR(profile.Velocity(), velocityBefore, 0.0);
	VHAL_CHECK_NEAR(profile.Acceleration(), accelerationBefore, 0.0);

	int failures = RunChecked(profile, previous, 9000);
	VHAL_CHECK_EQ(failures, 0);
	VHAL_CHECK(profile.Done());
	VHAL_CHECK_NEAR(profile.Position(), -5.0, 1e-4);
}


// The target changed at once and changed back: the plan toward the first target is replaced, and the second change reaches the first
// target again.
void CheckTargetChangedBack() {
	Online profile;
	profile.Reset(0.0f);
	profile.SetTarget(10.0f);

	float previous = 0.0f;
	RunChecked(profile, previous, 200);
	profile.SetTarget(3.0f);
	RunChecked(profile, previous, 300);
	profile.SetTarget(10.0f);

	int failures = RunChecked(profile, previous, 8000);
	VHAL_CHECK_EQ(failures, 0);
	VHAL_CHECK(profile.Done());
	VHAL_CHECK_NEAR(profile.Position(), 10.0, 1e-4);
}


// A target changed at every tick, between two values: the limits hold at every tick, and the last target is reached once the changes
// stop.
void CheckTargetChangedAtManyTicks() {
	Online profile;
	profile.Reset(0.0f);

	float previous = 0.0f;
	int failures = 0;
	for (int step = 0; step < 2000; ++step) {
		profile.SetTarget(step % 2 == 0 ? 6.0f : -4.0f);
		if (!StepChecked(profile, previous)) {
			++failures;
		}
	}
	VHAL_CHECK_EQ(failures, 0);

	profile.SetTarget(2.0f);
	failures = RunChecked(profile, previous, 8000);
	VHAL_CHECK_EQ(failures, 0);
	VHAL_CHECK_NEAR(profile.Position(), 2.0, 1e-4);
}


// The same target given at every tick keeps the plan: the profile reaches the target at the duration of one plan, not later.
void CheckSameTargetKeepsPlan() {
	Online profile;
	profile.Reset(0.0f);

	float previous = 0.0f;
	for (int step = 0; step < 6000; ++step) {
		profile.SetTarget(10.0f);
		StepChecked(profile, previous);
	}
	VHAL_CHECK(profile.Done());
	VHAL_CHECK_NEAR(profile.Position(), 10.0, 1e-4);
}


// A velocity limit lowered during a motion from 2 to 0.5. The running plan keeps the limit it was planned with: the speed stays within
// the old limit and is still above the new one while the plan runs. A SetTarget with the target the profile already has keeps the plan
// and applies no new limit, so the speed does not change at it. A SetTarget with a new target plans from the current state with the new
// limit: the brake takes the speed from 2 to rest, and after the brake the speed stays within 0.5 and reaches it.
void CheckLoweredLimitDuringMotion() {
	Online profile;
	profile.Reset(0.0f);
	profile.SetTarget(10.0f);

	float previous = 0.0f;
	RunChecked(profile, previous, 1000);
	VHAL_CHECK_NEAR(profile.Velocity(), 2.0, 1e-3);

	profile.SetVelocityLimit(0.5f);
	bool withinOldLimit = true;
	for (int step = 0; step < 500; ++step) {
		StepChecked(profile, previous);
		withinOldLimit = withinOldLimit && profile.Velocity() <= 2.0f + 1e-3f;
	}
	VHAL_CHECK(withinOldLimit);
	VHAL_CHECK(profile.Velocity() > 0.5f + 1e-3f);

	const float speedBefore = profile.Velocity();
	profile.SetTarget(10.0f);
	VHAL_CHECK(profile.Velocity() == speedBefore);

	bool brakeEnded = false;
	bool duringBrakeWithinOld = true;
	bool afterBrakeWithinNew = true;
	float highestAfterBrake = 0.0f;
	profile.SetTarget(12.0f);
	for (int step = 0; step < 2000; ++step) {
		StepChecked(profile, previous);
		const float speed = profile.Velocity();
		if (!brakeEnded) {
			brakeEnded = speed <= 1e-3f;
			duringBrakeWithinOld = duringBrakeWithinOld && speed <= 2.0f + 1e-3f;
		} else {
			afterBrakeWithinNew = afterBrakeWithinNew && speed <= 0.5f + 1e-3f;
			highestAfterBrake = std::fmax(highestAfterBrake, speed);
		}
	}
	VHAL_CHECK(brakeEnded);
	VHAL_CHECK(duringBrakeWithinOld);
	VHAL_CHECK(afterBrakeWithinNew);
	VHAL_CHECK(highestAfterBrake >= 0.49f);
}


// A limit set to zero does not plan: the profile keeps its state and does not move toward the new target.
void CheckNonPositiveLimitDoesNotPlan() {
	Online profile;
	profile.Reset(0.0f);
	profile.SetVelocityLimit(0.0f);
	profile.SetTarget(5.0f);
	VHAL_CHECK(profile.Done());
	VHAL_CHECK_NEAR(profile.Position(), 0.0, 0.0);
}


}


int main() {
	CheckMoveFromRest();
	CheckTargetChangedMidMotion();
	CheckTargetChangedBack();
	CheckTargetChangedAtManyTicks();
	CheckSameTargetKeepsPlan();
	CheckNonPositiveLimitDoesNotPlan();
	CheckLoweredLimitDuringMotion();

	return VhalCheck::Finish("Motion.TestOnlineTrajectory");
}
