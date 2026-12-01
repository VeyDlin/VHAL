// Smallest arm, Cortex-M4 (single-precision FPU): two revolute joints in the standard convention, forward kinematics and Jacobian at one configuration.
#include <Utilities/Math/Robotics/Arm/Arm.h>


using Planar = Robotics::Arm<+[] {
	return Robotics::ArmBuilder<float>()
		.Standard()
		.Revolute(1.0f, 0.0f, 0.0f, 0.0f)
		.Revolute(1.0f, 0.0f, 0.0f, 0.0f);
}>;


float SizeRun(float target, float dt) {
	Planar arm;
	ColumnVector<2, float> q{};
	q.elements[0] = target;
	q.elements[1] = dt;
	const Matrix<4, 4, float> pose = arm.Forward(q);
	const Matrix<6, 2, float> jacobian = arm.Jacobian(q);
	return pose(0, 3) + jacobian(0, 1);
}
