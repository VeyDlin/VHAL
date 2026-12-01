// expect: SetDamping
#include <Utilities/Math/Robotics/Arm/Arm.h>

using Planar = Robotics::Arm<+[] {
	return Robotics::ArmBuilder<float>()
		.Modified()
		.Revolute(0.0f, 0.0f, 0.0f, 0.0f)
		.Revolute(1.0f, 0.0f, 0.0f, 0.0f);
}>;

void Tune() {
	Planar arm;
	arm.SetDamping(0.05f);
}
