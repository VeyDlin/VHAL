// expect: Arm: at least one joint
#include <Utilities/Math/Robotics/Arm/Arm.h>

using Planar = Robotics::Arm<+[] {
	return Robotics::ArmBuilder<float>().Modified();
}>;

static_assert(sizeof(Planar) > 0);
