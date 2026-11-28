// Largest profile, Cortex-M4: the online trajectory, with a target change at a tick.
#include <Utilities/Math/Motion/OnlineTrajectory.h>


using Axis = Motion::OnlineTrajectory<+[] {
	return Motion::ProfileBuilder<float>().Velocity(2.0f).Acceleration(4.0f).Jerk(20.0f).Retarget();
}>;


float SizeRun(float target, float dt) {
	Axis axis;
	axis.Reset(0.0f);
	axis.SetTarget(target);
	axis.Step(dt);
	axis.SetTarget(0.0f);
	axis.Step(dt);
	return axis.Position() + axis.Velocity() + axis.Acceleration();
}
