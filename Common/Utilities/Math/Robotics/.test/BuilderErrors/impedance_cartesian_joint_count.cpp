// expect: the arm's joint count differs from Cartesian<Arm>()
#include <Utilities/Math/Robotics/Arm/Arm.h>
#include <Utilities/Math/Robotics/Control/Impedance.h>

using Two = Robotics::Arm<+[] {
	return Robotics::ArmBuilder<float>()
		.Modified()
		.Revolute(0.0f, 0.0f, 0.0f, 0.0f)
		.Revolute(1.0f, 0.0f, 0.0f, 0.0f);
}>;

using Three = Robotics::Arm<+[] {
	return Robotics::ArmBuilder<float>()
		.Modified()
		.Revolute(0.0f, 0.0f, 0.0f, 0.0f)
		.Revolute(1.0f, 0.0f, 0.0f, 0.0f)
		.Revolute(0.5f, 0.0f, 0.0f, 0.0f);
}>;

using Control = Robotics::Impedance<+[] {
	return Robotics::ImpedanceBuilder<float>()
		.Impedance()
		.Cartesian<Three>()
		.Mass(2.0f)
		.Damping(40.0f)
		.Stiffness(400.0f);
}>;

void Use() {
	Control control;
	Two arm;
	ColumnVector<3, float> vector{};
	control.Torque(arm, vector, vector, vector, vector, vector);
}
