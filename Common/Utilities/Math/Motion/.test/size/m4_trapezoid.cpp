// Smallest profile, Cortex-M4: the trapezoid, planned and stepped to the end.
#include <Utilities/Math/Motion/TrapezoidalProfile.h>


using Move = Motion::TrapezoidalProfile<+[] {
	return Motion::ProfileBuilder<float>().Velocity(2.0f).Acceleration(4.0f);
}>;


float SizeRun(float target, float dt) {
	Move move;
	move.Plan(0.0f, target);
	while (!move.Done()) {
		move.Step(dt);
	}
	return move.Position() + move.Velocity() + move.Acceleration();
}
