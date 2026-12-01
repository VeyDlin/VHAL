// expect: Impedance: Force is the axis law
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
		.Impedance()
		.Cartesian<Planar>()
		.Mass(2.0f)
		.Damping(40.0f)
		.Stiffness(400.0f);
}>;

void Use() {
	Control control;
	control.Force(0.0f, 0.0f, 0.0f, 0.0f, 0.0f);
}
