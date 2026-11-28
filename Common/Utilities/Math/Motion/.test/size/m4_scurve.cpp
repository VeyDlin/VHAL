// Typical profile, Cortex-M4: the seven-segment S-curve, planned, stepped and read.
#include <Utilities/Math/Motion/SCurveProfile.h>


using Move = Motion::SCurveProfile<+[] {
	return Motion::ProfileBuilder<float>().Velocity(2.0f).Acceleration(4.0f).Jerk(20.0f);
}>;


float SizeRun(float target, float dt) {
	Move move;
	move.Plan(0.0f, target);
	while (!move.Done()) {
		move.Step(dt);
	}
	return move.Position() + move.Velocity() + move.Acceleration();
}
