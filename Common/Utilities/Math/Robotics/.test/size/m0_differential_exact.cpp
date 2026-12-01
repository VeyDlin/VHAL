// Largest differential drive, Cortex-M0+ (no FPU, the float forms in software): the exact arc integration, one update of the pose.
#include <Utilities/Math/Robotics/Mobile/DifferentialDrive.h>


using Odometry = Robotics::DifferentialDrive<+[] {
	return Robotics::DifferentialDriveBuilder<float>().WheelRadius(0.05f).Track(0.30f).ExactArc();
}>;


float SizeRun(float target, float dt) {
	Odometry drive;
	drive.Update(target, target * 0.5f, dt);
	Robotics::PlanarPose<float> pose = drive.Pose();
	return pose.x + pose.y + pose.theta;
}
