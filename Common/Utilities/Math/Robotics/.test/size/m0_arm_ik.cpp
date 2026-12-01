// Typical arm, Cortex-M0+ (no FPU): the planar three-joint arm with inverse kinematics on the position, in single precision (in software).
// The probe calls the solver, so the inverse kinematics is built in.
#include <Utilities/Math/Robotics/Arm/Arm.h>


using Planar = Robotics::Arm<+[] {
	return Robotics::ArmBuilder<float>()
		.Modified()
		.Revolute(0.0f, 0.0f, 0.0f, 0.0f)
		.Revolute(1.0f, 0.0f, 0.0f, 0.0f)
		.Revolute(0.5f, 0.0f, 0.0f, 0.0f)
		.InverseKinematics(Robotics::Task::position, 20, 0.05f);
}>;


float SizeRun(float target, float dt) {
	Planar arm;
	ColumnVector<3, float> q{};
	q.elements[0] = target;
	q.elements[1] = dt;
	const Matrix<4, 4, float> pose = arm.Forward(q);
	const ResultStatus damping = arm.SetDamping(0.05f);
	const ResultStatus solved = arm.Solve(pose, q, 20);
	return pose(0, 3) * (damping == ResultStatus::ok ? 1.0f : 0.0f) * (solved == ResultStatus::ok ? 1.0f : 0.0f) + q.elements[1];
}
