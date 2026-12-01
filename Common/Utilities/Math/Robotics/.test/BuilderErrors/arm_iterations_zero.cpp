// expect: Arm: InverseKinematics needs at least one iteration
#include <Utilities/Math/Robotics/Arm/Arm.h>

using Planar = Robotics::Arm<+[] {
	return Robotics::ArmBuilder<float>()
		.Modified()
		.Revolute(0.0f, 0.0f, 0.0f, 0.0f)
		.Revolute(1.0f, 0.0f, 0.0f, 0.0f)
		.InverseKinematics(Robotics::Task::position, 0, 0.05f);
}>;

static_assert(sizeof(Planar) > 0);
