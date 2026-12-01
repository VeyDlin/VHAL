// Largest arm of this stage, Cortex-M4 (single-precision FPU): six joints, one prismatic, double precision forward kinematics and Jacobian.
#include <Utilities/Math/Robotics/Arm/Arm.h>


using Wrist = Robotics::Arm<+[] {
	return Robotics::ArmBuilder<double>()
		.Modified()
		.Revolute(0.0, 0.25, 0.1, 0.0)
		.Revolute(0.3, 0.0, 0.0, 0.0)
		.Prismatic(0.0, -0.25, 0.0, 0.0)
		.Revolute(0.0, 0.25, 0.0, 0.0)
		.Revolute(0.0, -0.25, 0.0, 0.0)
		.Revolute(0.0, 0.0, 0.1, 0.0);
}>;


float SizeRun(float target, float dt) {
	Wrist arm;
	ColumnVector<6, double> q{};
	q.elements[0] = static_cast<double>(target);
	q.elements[2] = static_cast<double>(dt);
	const Matrix<4, 4, double> pose = arm.Forward(q);
	const Matrix<6, 6, double> jacobian = arm.Jacobian(q);
	return static_cast<float>(pose(0, 3) + jacobian(0, 2));
}
