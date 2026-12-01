// expect: Cartesian admittance is not in this version
#include <Utilities/Math/Robotics/Arm/Arm.h>
#include <Utilities/Math/Robotics/Control/Impedance.h>

using Planar = Robotics::Arm<+[] {
	return Robotics::ArmBuilder<float>()
		.Modified()
		.Revolute(0.0f, 0.0f, 0.0f, 0.0f)
		.Revolute(1.0f, 0.0f, 0.0f, 0.0f);
}>;

using Control = Robotics::Impedance<+[] {
	return Robotics::ImpedanceBuilder<float>()
		.Admittance()
		.Period(0.01f)
		.Cartesian<Planar>()
		.Mass(2.0f)
		.Damping(40.0f)
		.Stiffness(400.0f);
}>;

static_assert(sizeof(Control) > 0);
