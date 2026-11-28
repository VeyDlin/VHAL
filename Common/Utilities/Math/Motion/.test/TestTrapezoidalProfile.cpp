#include <Utilities/Math/Motion/TrapezoidalProfile.h>
#include <VhalCheck.h>
#include <cmath>


// Host tests of the trapezoidal profile: the phase times against the closed form, the triangle of a short move, the distance by
// summing the velocity, the limits at every tick, the direction, the empty plan, and the setter that takes effect at the next plan.


namespace {


using Trapezoid = Motion::TrapezoidalProfile<+[] {
	return Motion::ProfileBuilder<float>().Velocity(2.0f).Acceleration(4.0f);
}>;


// Runs a move to the end, checking the limits at every tick. The tick is dt seconds. The distance covered is the sum of the
// velocity times dt, which differs from the exact distance by at most the largest velocity times dt.
template<typename Profile>
bool RunChecked(Profile& move, float velocityLimit, float accelerationLimit, float dt, float distanceAbsolute) {
	const float eps = 1e-5f;
	float summed = 0.0f;
	int ticks = 0;

	while (!move.Done() && ticks < 100000) {
		move.Step(dt);
		++ticks;

		float velocity = move.Velocity();
		float acceleration = move.Acceleration();
		bool velocityOk = std::fabs(velocity) <= velocityLimit + eps;
		bool accelerationOk = std::fabs(acceleration) <= accelerationLimit + eps;
		VHAL_CHECK(velocityOk);
		VHAL_CHECK(accelerationOk);
		if (!velocityOk || !accelerationOk) {
			return false;
		}
		summed = summed + velocity * dt;
	}

	VHAL_CHECK(move.Done());
	VHAL_CHECK_NEAR(std::fabs(summed), distanceAbsolute, velocityLimit * dt + eps);
	return ticks < 100000;
}


// D = 10, v = 2, a = 4: the ramp distance is v^2 / (2a) = 0.5, so the move cruises. The accelerate is v / a = 0.5, the cruise is
// (D - 2 * 0.5) / v = 4.5, and the total is D / v + v / a = 5.5.
void CheckFullMove() {
	Trapezoid move;
	move.Plan(0.0f, 10.0f);

	Trapezoid::PhaseTimes times = move.Phases();
	VHAL_CHECK_NEAR(times.accelerate, 0.5, 1e-6);
	VHAL_CHECK_NEAR(times.cruise, 4.5, 1e-6);
	VHAL_CHECK_NEAR(times.decelerate, 0.5, 1e-6);
	VHAL_CHECK_NEAR(move.Duration(), 5.5, 1e-6);

	RunChecked(move, 2.0f, 4.0f, 0.001f, 10.0f);
	VHAL_CHECK_NEAR(move.Position(), 10.0, 1e-5);
}


// D = 0.5 is below the two ramps (2 * 0.5 = 1): a triangle with peak sqrt(a D) = sqrt(2), accelerate sqrt(2) / 4, no cruise, and a total
// of 2 sqrt(D / a) = 2 * sqrt(0.125).
void CheckTriangularMove() {
	Trapezoid move;
	move.Plan(0.0f, 0.5f);

	Trapezoid::PhaseTimes times = move.Phases();
	double accelerate = std::sqrt(2.0) / 4.0;
	VHAL_CHECK_NEAR(times.accelerate, accelerate, 1e-6);
	VHAL_CHECK_NEAR(times.cruise, 0.0, 0.0);
	VHAL_CHECK_NEAR(move.Duration(), 2.0 * std::sqrt(0.125), 1e-6);

	// The peak is not the velocity limit: the velocity at the middle of the move is sqrt(2), below v = 2.
	move.Step(static_cast<float>(accelerate));
	VHAL_CHECK_NEAR(move.Velocity(), std::sqrt(2.0), 1e-5);

	move.Plan(0.0f, 0.5f);
	RunChecked(move, 2.0f, 4.0f, 0.0005f, 0.5f);
	VHAL_CHECK_NEAR(move.Position(), 0.5, 1e-5);
}


// Moving down: the same move from 10 to 0 ends at 0, with the velocity and the acceleration of the direction of the move.
void CheckReverseMove() {
	Trapezoid move;
	move.Plan(10.0f, 0.0f);

	move.Step(1.0f);
	VHAL_CHECK_NEAR(move.Velocity(), -2.0f, 1e-6);
	VHAL_CHECK_NEAR(move.Acceleration(), 0.0f, 1e-6);

	move.Plan(10.0f, 0.0f);
	RunChecked(move, 2.0f, 4.0f, 0.001f, 10.0f);
	VHAL_CHECK_NEAR(move.Position(), 0.0, 1e-5);
}


// The acceleration is +a in the accelerate, 0 in the cruise and -a in the decelerate. Checked at the middle of each phase.
void CheckPhaseAccelerations() {
	Trapezoid move;
	move.Plan(0.0f, 10.0f);

	move.Step(0.25f);
	VHAL_CHECK_NEAR(move.Acceleration(), 4.0f, 1e-6);

	move.Step(2.0f);
	VHAL_CHECK_NEAR(move.Acceleration(), 0.0f, 1e-6);

	move.Step(3.0f);
	VHAL_CHECK_NEAR(move.Acceleration(), -4.0f, 1e-6);
	VHAL_CHECK(!move.Done());

	move.Step(0.5f);
	VHAL_CHECK(move.Done());
	VHAL_CHECK_NEAR(move.Acceleration(), 0.0f, 1e-6);
}


// A move from a point to the same point is done at once and does not move.
void CheckEmptyMove() {
	Trapezoid move;
	move.Plan(3.0f, 3.0f);
	VHAL_CHECK(move.Done());
	VHAL_CHECK_NEAR(move.Position(), 3.0, 0.0);
}


// The velocity limit setter applies to the next plan only: the running move keeps its duration, and the next plan takes the new limit.
// With v = 1 and a = 4 over D = 10: the accelerate is v / a = 0.25 and the cruise is (D - v^2 / a) / v = 9.75, a total of 10.25.
void CheckSetterAppliesAtNextPlan() {
	Trapezoid move;
	move.Plan(0.0f, 10.0f);
	move.SetVelocityLimit(1.0f);
	VHAL_CHECK_NEAR(move.Duration(), 5.5, 1e-6);

	move.Plan(0.0f, 10.0f);
	VHAL_CHECK_NEAR(move.Duration(), 10.25, 1e-6);
	VHAL_CHECK_NEAR(move.Phases().cruise, 9.75, 1e-6);
}


}


int main() {
	CheckFullMove();
	CheckTriangularMove();
	CheckReverseMove();
	CheckPhaseAccelerations();
	CheckEmptyMove();
	CheckSetterAppliesAtNextPlan();

	return VhalCheck::Finish("Motion.TestTrapezoidalProfile");
}
