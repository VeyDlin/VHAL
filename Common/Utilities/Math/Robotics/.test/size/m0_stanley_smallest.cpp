// Smallest Stanley controller, Cortex-M0+ (no FPU, the float forms in software): the gain only, one steering of a path of three points.
#include <Utilities/Math/Robotics/Path/Stanley.h>


using Lateral = Robotics::Stanley<+[] {
	return Robotics::StanleyBuilder<float>().Gain(1.0f);
}>;


float SizeRun(float target, float dt) {
	Robotics::PlanePoint<float> path[3] = {
		Robotics::PlanePoint<float>{0.0f, 0.0f},
		Robotics::PlanePoint<float>{1.0f, target},
		Robotics::PlanePoint<float>{2.0f, dt}};
	Lateral lateral;
	lateral.Track(path, Robotics::PlanarPose<float>{target, dt, 0.0f}, target);
	return lateral.Steering();
}
