// Largest arm of this stage, Cortex-M0+ (no FPU): six joints, one prismatic, joint limits, inverse kinematics on the pose and a step limit,
// in double precision (in software). The probe calls every member, so each module is built in.
#include <Utilities/Math/Robotics/Arm/Arm.h>


using Wrist = Robotics::Arm<+[] {
	return Robotics::ArmBuilder<double>()
		.Modified()
		.Revolute(0.0, 0.25, 0.1, 0.0)
		.Revolute(0.3, 0.0, 0.0, 0.0)
		.Prismatic(0.0, -0.25, 0.0, 0.0)
		.Revolute(0.0, 0.25, 0.0, 0.0)
		.Revolute(0.0, -0.25, 0.0, 0.0)
		.Revolute(0.0, 0.0, 0.1, 0.0)
		.JointLimits()
		.InverseKinematics(Robotics::Task::pose, 20, 0.05)
		.StepLimit(0.0318);
}>;


float SizeRun(float target, float dt) {
	Wrist arm;
	ColumnVector<6, double> q{};
	q.elements[0] = static_cast<double>(target);
	q.elements[2] = static_cast<double>(dt);
	const Matrix<4, 4, double> pose = arm.Forward(q);
	const Matrix<6, 6, double> jacobian = arm.Jacobian(q);
	const ResultStatus limits = arm.SetJointLimits(2, 0.0, 0.25);
	const ResultStatus damping = arm.SetDamping(0.05);
	const ResultStatus stepLimit = arm.SetStepLimit(0.0318);
	const ResultStatus solved = arm.Solve(pose, q, 20);
	return static_cast<float>(pose(0, 3) + jacobian(0, 2)) * (limits == ResultStatus::ok ? 1.0f : 0.0f) * (damping == ResultStatus::ok ? 1.0f : 0.0f) * (stepLimit == ResultStatus::ok ? 1.0f : 0.0f) * (solved == ResultStatus::ok ? 1.0f : 0.0f);
}
