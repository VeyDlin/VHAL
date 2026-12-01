// expect: Arm: Modified and Standard are exclusive
#include <Utilities/Math/Robotics/Arm/Arm.h>

using Planar = Robotics::Arm<+[] {
	return Robotics::ArmBuilder<float>()
		.Modified()
		.Standard()
		.Revolute(0.0f, 0.0f, 0.0f, 0.0f)
		.Revolute(1.0f, 0.0f, 0.0f, 0.0f);
}>;

static_assert(sizeof(Planar) > 0);
