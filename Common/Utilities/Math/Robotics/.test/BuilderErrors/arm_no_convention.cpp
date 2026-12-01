// expect: Arm: Convention is required
#include <Utilities/Math/Robotics/Arm/Arm.h>

using Planar = Robotics::Arm<+[] {
	return Robotics::ArmBuilder<float>().Revolute(0.0f, 0.0f, 0.0f, 0.0f);
}>;

static_assert(sizeof(Planar) > 0);
