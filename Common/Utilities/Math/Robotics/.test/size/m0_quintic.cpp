// The quintic segment, Cortex-M0+ (no FPU, the float forms in software): planned from rest to a target and evaluated at one time.
#include <Utilities/Math/Robotics/Spline/Quintic.h>


float SizeRun(float target, float dt) {
	Robotics::Spline::QuinticSegment<float> segment;
	segment.Plan(Robotics::Spline::BoundaryState<float>{0.0f, 0.0f, 0.0f}, Robotics::Spline::BoundaryState<float>{target, 0.0f, 0.0f}, 2.0f + dt);
	Motion::ProfileState<float> state = segment.At(dt);
	return state.position + state.velocity + state.acceleration;
}
