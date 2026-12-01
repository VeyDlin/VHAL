// Largest pure pursuit, Cortex-M0+ (no FPU, the float forms in software): an adaptive lookahead and the steering angle output, one track of a path of three points.
#include <Utilities/Math/Robotics/Path/PurePursuit.h>


using Follow = Robotics::PurePursuit<+[] {
	return Robotics::PurePursuitBuilder<float>().AdaptiveLookahead(0.8f, 0.3f, 2.0f).Wheelbase(2.5f);
}>;


float SizeRun(float target, float dt) {
	Robotics::Point<float> path[3] = {
		Robotics::Point<float>{0.0f, 0.0f},
		Robotics::Point<float>{1.0f, target},
		Robotics::Point<float>{2.0f, dt}};
	Follow follow;
	follow.Track(path, Robotics::PlanarPose<float>{target, dt, 0.0f}, target);
	return follow.Steering();
}
