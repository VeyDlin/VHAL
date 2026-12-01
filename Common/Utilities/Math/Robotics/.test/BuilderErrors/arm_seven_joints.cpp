// expect: Arm: at most six joints
#include <Utilities/Math/Robotics/Arm/Arm.h>

using Seven = Robotics::Arm<+[] {
	return Robotics::ArmBuilder<float>()
		.Modified()
		.Revolute(0.0f, 0.0f, 0.0f, 0.0f)
		.Revolute(0.0f, 0.0f, 0.0f, 0.0f)
		.Revolute(0.0f, 0.0f, 0.0f, 0.0f)
		.Revolute(0.0f, 0.0f, 0.0f, 0.0f)
		.Revolute(0.0f, 0.0f, 0.0f, 0.0f)
		.Revolute(0.0f, 0.0f, 0.0f, 0.0f)
		.Revolute(0.0f, 0.0f, 0.0f, 0.0f);
}>;

static_assert(sizeof(Seven) > 0);
