// Cartesian impedance, Cortex-M0+ (no FPU): the planar three-joint arm, the saturation per axis, the torque through the arm's linear
// Jacobian, in single precision (in software). The probe calls Torque, so the Cartesian law is built in.
#include <Utilities/Math/Robotics/Arm/Arm.h>
#include <Utilities/Math/Robotics/Control/Impedance.h>


using Planar = Robotics::Arm<+[] {
	return Robotics::ArmBuilder<float>()
		.Modified()
		.Revolute(0.0f, 0.0f, 0.0f, 0.0f)
		.Revolute(1.0f, 0.0f, 0.0f, 0.0f)
		.Revolute(0.5f, 0.0f, 0.0f, 0.0f);
}>;


using Control = Robotics::Impedance<+[] {
	return Robotics::ImpedanceBuilder<float>()
		.Impedance()
		.Cartesian<Planar>()
		.Mass(2.0f)
		.Damping(40.0f)
		.Stiffness(400.0f)
		.Saturation(30.0f);
}>;


float SizeRun(float target, float dt) {
	Control control;
	Planar arm;
	ColumnVector<3, float> q{};
	q.elements[0] = target;
	q.elements[1] = dt;
	const ColumnVector<3, float> zero{};
	const ColumnVector<3, float> torque = control.Torque(arm, q, zero, zero, zero, zero);
	return torque.elements[0] + torque.elements[1];
}
