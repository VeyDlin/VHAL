#include <Utilities/Math/Motion/SCurveProfile.h>
#include <VhalCheck.h>
#include <cmath>


// Host tests of the seven-segment S-curve: the hand-worked case (jerk 10, acceleration 2, velocity 3), the four cases of the table
// with their closed-form totals, the boundaries between the cases, the limits of the velocity, the acceleration and the jerk at every
// tick, the distance by summing the velocity, and the direction.


namespace {


using Curve = Motion::SCurveProfile<+[] {
	return Motion::ProfileBuilder<float>().Velocity(3.0f).Acceleration(2.0f).Jerk(10.0f);
}>;


// Runs a move to the end with the limits of the setters, checking the velocity, the acceleration and the jerk at every tick. The jerk
// is the first difference of the acceleration over the tick. Returns false when a check failed.
bool RunChecked(Curve& move, float velocityLimit, float accelerationLimit, float jerkLimit, float dt, float distance, float target) {
	const float eps = 1e-4f;
	// The jerk is the first difference of the acceleration divided by the tick. The clock is a float sum, and a float time near t has a
	// rounding of 2^-23 t, which moves the acceleration by jerk times that rounding. The bound is that error over one tick, twice (both
	// samples), for the duration of the move.
	const float timeRounding = 1.1920929e-7f * move.Duration();
	const float jerkEps = 2.0f * jerkLimit * timeRounding / dt + 2.0f * accelerationLimit * 1.1920929e-7f / dt + 1e-4f;
	float previousAcceleration = 0.0f;
	float summed = 0.0f;
	int ticks = 0;

	while (!move.Done() && ticks < 100000) {
		move.Step(dt);
		++ticks;

		float velocity = move.Velocity();
		float acceleration = move.Acceleration();
		float jerk = (acceleration - previousAcceleration) / dt;

		bool velocityOk = std::fabs(velocity) <= velocityLimit + eps;
		bool accelerationOk = std::fabs(acceleration) <= accelerationLimit + eps;
		bool jerkOk = std::fabs(jerk) <= jerkLimit + jerkEps;
		VHAL_CHECK(velocityOk);
		VHAL_CHECK(accelerationOk);
		VHAL_CHECK(jerkOk);
		if (!velocityOk || !accelerationOk || !jerkOk) {
			return false;
		}

		previousAcceleration = acceleration;
		summed = summed + velocity * dt;
	}

	VHAL_CHECK(move.Done());
	VHAL_CHECK_NEAR(std::fabs(summed), distance, velocityLimit * dt + eps);
	VHAL_CHECK_NEAR(move.Position(), target, 1e-4);
	return ticks < 100000;
}


// D = 10 with v = 3, a = 2, j = 10: tJ = a / j = 0.2, tA = v / a - tJ = 1.3, tV = D / v - (tA + 2 tJ) = 1.6333, total 5.0333.
// The first half of the move (three segments) covers v (tA + 2 tJ) / 2 = 2.55, the figure of the worked case.
void CheckWorkedCase() {
	Curve move;
	move.SetVelocityLimit(3.0f);
	move.SetAccelerationLimit(2.0f);
	move.SetJerkLimit(10.0f);
	move.Plan(0.0f, 10.0f);

	Curve::PhaseTimes times = move.Phases();
	VHAL_CHECK_NEAR(times.jerk, 0.2, 1e-6);
	VHAL_CHECK_NEAR(times.hold, 1.3, 1e-6);
	VHAL_CHECK_NEAR(times.cruise, 10.0 / 3.0 - 1.7, 1e-6);
	VHAL_CHECK_NEAR(move.Duration(), 10.0 / 3.0 + 1.5 + 0.2, 1e-6);

	RunChecked(move, 3.0f, 2.0f, 10.0f, 0.001f, 10.0f, 10.0f);
}


// The first half of the worked case at the end of its third segment (t = tJ + tA + tJ = 1.7): the velocity is 3 and the acceleration 0,
// the distance is 2.55.
void CheckHalfOfWorkedCase() {
	Curve move;
	move.Plan(0.0f, 10.0f);
	move.Step(1.7f);
	VHAL_CHECK_NEAR(move.Velocity(), 3.0f, 1e-5);
	VHAL_CHECK_NEAR(move.Acceleration(), 0.0f, 1e-5);
	VHAL_CHECK_NEAR(move.Position(), 2.55, 1e-5);
}


// Velocity-limited: v = 0.3 is below a^2 / j = 0.4, and D = 1 covers the two jerk segments. tJ = sqrt(v / j), no hold, the cruise is
// D / v - 2 tJ, and the total is D / v + 2 sqrt(v / j).
void CheckVelocityLimitedCase() {
	Curve move;
	move.SetVelocityLimit(0.3f);
	move.SetAccelerationLimit(2.0f);
	move.SetJerkLimit(10.0f);
	move.Plan(0.0f, 1.0f);

	double jerkTime = std::sqrt(0.03);
	Curve::PhaseTimes times = move.Phases();
	VHAL_CHECK_NEAR(times.jerk, jerkTime, 1e-6);
	VHAL_CHECK_NEAR(times.hold, 0.0, 0.0);
	VHAL_CHECK_NEAR(times.cruise, 1.0 / 0.3 - 2.0 * jerkTime, 1e-6);
	VHAL_CHECK_NEAR(move.Duration(), 1.0 / 0.3 + 2.0 * jerkTime, 1e-6);

	RunChecked(move, 0.3f, 2.0f, 10.0f, 0.0005f, 1.0f, 1.0f);
}


// No cruise, acceleration reached: v = 3 is above a^2 / j, and D = 2 is below the full case (5.1). The peak is
// vp = a / 2 (sqrt(tJ^2 + 4 D / a) - tJ), the hold is vp / a - tJ, and the total is 2 (vp / a + tJ).
void CheckNoCruiseAccelerationReached() {
	Curve move;
	move.SetVelocityLimit(3.0f);
	move.SetAccelerationLimit(2.0f);
	move.SetJerkLimit(10.0f);
	move.Plan(0.0f, 2.0f);

	double peak = (std::sqrt(0.04 + 4.0 * 2.0 / 2.0) - 0.2);
	Curve::PhaseTimes times = move.Phases();
	VHAL_CHECK_NEAR(times.jerk, 0.2, 1e-6);
	VHAL_CHECK_NEAR(times.hold, peak / 2.0 - 0.2, 1e-6);
	VHAL_CHECK_NEAR(times.cruise, 0.0, 0.0);
	VHAL_CHECK_NEAR(move.Duration(), 2.0 * (peak / 2.0 + 0.2), 1e-6);

	RunChecked(move, 3.0f, 2.0f, 10.0f, 0.0005f, 2.0f, 2.0f);
}


// Neither: D = 0.02 is below the acceleration-reached distance 2 a^3 / j^2 = 0.16, and the peak velocity is below a^2 / j. The jerk time
// is cbrt(D / (2 j)) = 0.1, the peak is j tJ^2 = 0.1 and the total is 4 tJ = 0.4.
void CheckNoCruiseNoHold() {
	Curve move;
	move.SetVelocityLimit(3.0f);
	move.SetAccelerationLimit(2.0f);
	move.SetJerkLimit(10.0f);
	move.Plan(0.0f, 0.02f);

	Curve::PhaseTimes times = move.Phases();
	VHAL_CHECK_NEAR(times.jerk, 0.1, 1e-6);
	VHAL_CHECK_NEAR(times.hold, 0.0, 0.0);
	VHAL_CHECK_NEAR(times.cruise, 0.0, 0.0);
	VHAL_CHECK_NEAR(move.Duration(), 0.4, 1e-6);

	RunChecked(move, 3.0f, 2.0f, 10.0f, 0.00005f, 0.02f, 0.02f);
}


// The two formulas that meet at a boundary agree there: the full case and the no-cruise case at D = v (v / a + tJ) = 5.1, the
// velocity-limited case and the no-cruise case at v = a^2 / j = 0.4 (D = 0.16), and the no-cruise case and the no-hold case at
// peak = a^2 / j (D = 0.16). The totals must match to the float precision of the plan.
void CheckBoundaries() {
	Curve move;
	move.SetVelocityLimit(3.0f);
	move.SetAccelerationLimit(2.0f);
	move.SetJerkLimit(10.0f);
	move.Plan(0.0f, 5.1f);
	VHAL_CHECK_NEAR(move.Duration(), 3.4, 1e-4);

	move.SetVelocityLimit(0.4f);
	move.Plan(0.0f, 0.16f);
	VHAL_CHECK_NEAR(move.Duration(), 0.8, 1e-4);

	move.SetVelocityLimit(3.0f);
	move.Plan(0.0f, 0.16f);
	VHAL_CHECK_NEAR(move.Duration(), 0.8, 1e-4);
}


// Moving down: the same move from 10 to 0 ends at 0 with the velocity of the direction of the move, and it obeys the same limits.
void CheckReverseMove() {
	Curve move;
	move.SetVelocityLimit(3.0f);
	move.SetAccelerationLimit(2.0f);
	move.SetJerkLimit(10.0f);
	move.Plan(10.0f, 0.0f);

	move.Step(1.7f);
	VHAL_CHECK_NEAR(move.Velocity(), -3.0f, 1e-5);
	VHAL_CHECK_NEAR(move.Position(), 10.0 - 2.55, 1e-5);

	move.Plan(10.0f, 0.0f);
	RunChecked(move, 3.0f, 2.0f, 10.0f, 0.001f, 10.0f, 0.0f);
}


}


int main() {
	CheckWorkedCase();
	CheckHalfOfWorkedCase();
	CheckVelocityLimitedCase();
	CheckNoCruiseAccelerationReached();
	CheckNoCruiseNoHold();
	CheckBoundaries();
	CheckReverseMove();

	return VhalCheck::Finish("Motion.TestSCurveProfile");
}
