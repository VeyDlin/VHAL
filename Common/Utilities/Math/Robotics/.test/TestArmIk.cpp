#include <Utilities/Math/Robotics/Arm/Arm.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <cmath>
#include <numbers>


// Host tests of the arm's inverse kinematics: damped least squares on the geometric Jacobian of Arm.h, the step dq = J^T (J J^T +
// lambda^2 I)^-1 e of the Newton-Raphson method with the pseudoinverse (Lynch and Park 2017, Modern Robotics, ch. 6.2.2, eq. 6.6, read
// as extracted text; the damping is Wampler 1986 and Buss 2004, a labelled addition for the singular configurations).
//
// The planar arm is the one of TestArm: a1 = 1 m, a2 = 0.5 m, a third joint on the tip (zero linear column). Joint variables are in
// turns, one turn is 2 pi radians. The tip of the planar arm is x = cos(2 pi q1) + 0.5 cos(2 pi (q1 + q2)), y = sin(...) likewise.
//
// The convergence test of the solver is the tolerance of Arm.h: the norm of the position error is at most 1e-5 m, and the norm of
// the orientation error (in turns) at most 1e-5 turn. The checks below use the same error, so an ok status is a check of the pose.


namespace {


constexpr double kTurn = 2.0 * std::numbers::pi;


using Planar = Robotics::Arm<+[] {
	return Robotics::ArmBuilder<double>()
		.Modified()
		.Revolute(0.0, 0.0, 0.0, 0.0)
		.Revolute(1.0, 0.0, 0.0, 0.0)
		.Revolute(0.5, 0.0, 0.0, 0.0)
		.InverseKinematics(Robotics::Task::position, 20, 0.05);
}>;


using PlanarPose = Robotics::Arm<+[] {
	return Robotics::ArmBuilder<double>()
		.Modified()
		.Revolute(0.0, 0.0, 0.0, 0.0)
		.Revolute(1.0, 0.0, 0.0, 0.0)
		.Revolute(0.5, 0.0, 0.0, 0.0)
		.InverseKinematics(Robotics::Task::pose, 20, 0.05);
}>;


using PlanarStep = Robotics::Arm<+[] {
	return Robotics::ArmBuilder<double>()
		.Modified()
		.Revolute(0.0, 0.0, 0.0, 0.0)
		.Revolute(1.0, 0.0, 0.0, 0.0)
		.Revolute(0.5, 0.0, 0.0, 0.0)
		.InverseKinematics(Robotics::Task::position, 20, 0.05)
		.StepLimit(0.01);
}>;


using PlanarLimits = Robotics::Arm<+[] {
	return Robotics::ArmBuilder<double>()
		.Modified()
		.Revolute(0.0, 0.0, 0.0, 0.0)
		.Revolute(1.0, 0.0, 0.0, 0.0)
		.Revolute(0.5, 0.0, 0.0, 0.0)
		.JointLimits()
		.InverseKinematics(Robotics::Task::position, 50, 0.05);
}>;


using PlanarFloat = Robotics::Arm<+[] {
	return Robotics::ArmBuilder<float>()
		.Modified()
		.Revolute(0.0f, 0.0f, 0.0f, 0.0f)
		.Revolute(1.0f, 0.0f, 0.0f, 0.0f)
		.Revolute(0.5f, 0.0f, 0.0f, 0.0f)
		.InverseKinematics(Robotics::Task::position, 20, 0.05f);
}>;


// The owner's largest configuration (wave2-configs.md, Arm): six joints, one prismatic, joint limits, inverse kinematics on the pose and
// a step limit of 0.0318 turns (0.2 rad).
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


ColumnVector<3, double> Joints(double q1, double q2, double q3) {
	ColumnVector<3, double> q{};
	q.elements[0] = q1;
	q.elements[1] = q2;
	q.elements[2] = q3;
	return q;
}


// The pose with its translation moved by (dx, dy, dz) metres.
Matrix<4, 4, double> Offset(Matrix<4, 4, double> pose, double dx, double dy, double dz) {
	pose(0, 3) += dx;
	pose(1, 3) += dy;
	pose(2, 3) += dz;
	return pose;
}


// Checks the translation of the pose against the target to the Arm.h position tolerance, componentwise.
void CheckTranslation(const Matrix<4, 4, double>& reached, const Matrix<4, 4, double>& target, double tolerance) {
	VHAL_CHECK(std::abs(reached(0, 3) - target(0, 3)) <= tolerance);
	VHAL_CHECK(std::abs(reached(1, 3) - target(1, 3)) <= tolerance);
	VHAL_CHECK(std::abs(reached(2, 3) - target(2, 3)) <= tolerance);
}


// Derivation (before the run). The linearised error after one step is e' = lambda^2 (J J^T + lambda^2 I)^-1 e, so each singular value
// s of J contracts the error by lambda^2 / (s^2 + lambda^2). At the start configuration q* = (0.1, 0.15, 0) the two joint columns
// have |col1| = 2 pi |tip| = 2 pi 1.356 and |col2| = pi, and the determinant of the 2 by 2 position Jacobian is (2 pi)^2 0.5 sin(0.15 turn)
// = 15.97. The largest singular value is at most the Frobenius norm 9.08, so the smallest is at least 15.97 / 9.08 = 1.76, and the
// factor is at most 0.0025 / (3.1 + 0.0025), below 1e-3. The start is 0.01 turn away, so a few steps suffice; the bound on the steps
// is the builder's 20.
void CheckPositionConverges() {
	Planar arm;
	const Matrix<4, 4, double> target = arm.Forward(Joints(0.1, 0.15, 0.0));
	ColumnVector<3, double> q = Joints(0.11, 0.14, 0.0);

	const ResultStatus status = arm.Solve(target, q, 20);
	VHAL_CHECK(status == ResultStatus::ok);
	CheckTranslation(arm.Forward(q), target, 1e-5);

	VHAL_CHECK(std::abs(q.elements[0] - 0.1) <= 0.02);
	VHAL_CHECK(std::abs(q.elements[1] - 0.15) <= 0.02);
	VHAL_CHECK(q.elements[2] == 0.0);
}


// The pose task on the same planar arm. The third joint turns the tip about z and moves no point, so the target is reached with a
// third joint that differs from the target's zero. Derivation: the orientation rows of the Jacobian (rows 3 and 4 are zero, row 5 is
// (1, 1, 1) in turns per turn), and the 3 by 3 system of the x, y and z rows has the determinant of the position block, 15.97; its
// smallest singular value is at least 1.7 as above, so the contraction per step is below 1e-3, and the start is 0.01 turn away.
// The orientation tolerance is 1e-5 turn of the rotation vector, so each rotation entry differs from the target's by at most 2 times
// the angle, 2 pi 1e-5 = 6.3e-5 rad, and the bound on the entries is 2e-4.
void CheckPoseConverges() {
	PlanarPose arm;
	const Matrix<4, 4, double> target = arm.Forward(Joints(0.1, 0.15, 0.0));
	ColumnVector<3, double> q = Joints(0.11, 0.14, 0.02);

	const ResultStatus status = arm.Solve(target, q, 20);
	VHAL_CHECK(status == ResultStatus::ok);

	const Matrix<4, 4, double> reached = arm.Forward(q);
	CheckTranslation(reached, target, 1e-5);
	for (std::size_t row = 0; row < 2; row++) {
		for (std::size_t column = 0; column < 2; column++) {
			VHAL_CHECK(std::abs(reached(row, column) - target(row, column)) <= 2e-4);
		}
	}
}


// The damping bound of the solver: for the damped least squares operator the singular values are s / (s^2 + lambda^2), whose maximum
// over s is 1 / (2 lambda) (at s = lambda), so |dq| <= |e| / (2 lambda) for any configuration. Near the singular straight arm (q2 = 0),
// with lambda = 0.05 and a position error of 0.01 m, the bound on the step is 0.01 / 0.1 = 0.1 turn. The step is one Solve with steps = 1,
// without step limit or joint limits, so the change of q is exactly the step.
void CheckDampingBoundNearSingularity() {
	Planar arm;
	ColumnVector<3, double> q = Joints(0.1, 0.0, 0.0);
	const Matrix<4, 4, double> target = Offset(arm.Forward(q), 0.0, 0.01, 0.0);
	const ColumnVector<3, double> before = q;

	const ResultStatus status = arm.Solve(target, q, 1);
	VHAL_CHECK(status == ResultStatus::inProgress);

	double squared = 0.0;
	for (std::size_t joint = 0; joint < 3; joint++) {
		const double change = q.elements[joint] - before.elements[joint];
		squared += change * change;
	}

	VHAL_CHECK(std::sqrt(squared) <= 0.1 + 1e-12);
	VHAL_CHECK(std::sqrt(squared) > 0.0);
}


// The step limit: one step with a large error moves every joint by at most the limit, and the largest one by exactly the limit (the
// step is scaled, not clipped). The error is about 1.4 m, so the unscaled step is far above 0.01 turn.
void CheckStepLimit() {
	PlanarStep arm;
	const Matrix<4, 4, double> target = arm.Forward(Joints(0.25, 0.2, 0.0));
	ColumnVector<3, double> q = Joints(0.1, 0.1, 0.0);
	const ColumnVector<3, double> before = q;

	const ResultStatus status = arm.Solve(target, q, 1);
	VHAL_CHECK(status == ResultStatus::inProgress);

	double largest = 0.0;
	for (std::size_t joint = 0; joint < 3; joint++) {
		const double change = std::abs(q.elements[joint] - before.elements[joint]);
		VHAL_CHECK(change <= 0.01 + 1e-12);
		if (change > largest) {
			largest = change;
		}
	}

	VHAL_CHECK(std::abs(largest - 0.01) <= 1e-12);
}


// The joint limits: the target is out of reach for joint 2 in [0, 0.1] turn. Derivation: the tip's distance from the base is
// sqrt(1.25 + cos(2 pi q2)). The target (q2 = 0.2) is at sqrt(1.25 + cos(0.4 pi)) = 1.2487 m, below the smallest distance reachable
// with q2 in [0, 0.1], sqrt(1.25 + cos(0.2 pi)) = 1.435 m. So the error stays above 0.18 m, the status is inProgress, and joint 2 never
// leaves its limits in any of the 50 steps.
void CheckJointLimitsHold() {
	PlanarLimits arm;
	VHAL_CHECK(arm.SetJointLimits(1, 0.0, 0.1) == ResultStatus::ok);
	const Matrix<4, 4, double> target = arm.Forward(Joints(0.1, 0.2, 0.0));
	ColumnVector<3, double> q = Joints(0.1, 0.05, 0.0);

	const ResultStatus status = arm.Solve(target, q, 50);
	VHAL_CHECK(status == ResultStatus::inProgress);
	VHAL_CHECK(q.elements[1] >= 0.0);
	VHAL_CHECK(q.elements[1] <= 0.1);
}


// An initial q outside the limits: the target is the arm's own pose at q, so the error is zero at the entry. The joint limits are a
// contract of the answer, so q is clamped to them on entry, and the answer is inside [0, 0.1] whatever the status (ok or inProgress).
void CheckInitialOutsideLimitsClamped() {
	PlanarLimits arm;
	VHAL_CHECK(arm.SetJointLimits(1, 0.0, 0.1) == ResultStatus::ok);
	ColumnVector<3, double> q = Joints(0.1, 0.5, 0.0);
	const Matrix<4, 4, double> target = arm.Forward(q);

	const ResultStatus status = arm.Solve(target, q, 50);
	VHAL_CHECK(status == ResultStatus::ok || status == ResultStatus::inProgress);
	VHAL_CHECK(q.elements[1] >= 0.0);
	VHAL_CHECK(q.elements[1] <= 0.1);
}


// The refusals: a negative damping, a non-positive step limit, a lower limit above the upper one, an index out of range, a step count
// above the builder's maximum (q is not changed), and a zero damping at a configuration where the matrix J J^T is not positive definite.
// At q = 0 the x row of the Jacobian is exactly zero (every frame is the identity up to the offsets along x and the joint axes are
// along z), so J J^T has a zero diagonal entry and the Cholesky factorisation fails: singular.
void CheckRefusals() {
	Planar damping;
	VHAL_CHECK(damping.SetDamping(-0.1) == ResultStatus::invalidParameter);

	PlanarStep step;
	VHAL_CHECK(step.SetStepLimit(0.0) == ResultStatus::invalidParameter);
	VHAL_CHECK(step.SetStepLimit(-0.1) == ResultStatus::invalidParameter);

	PlanarLimits limits;
	VHAL_CHECK(limits.SetJointLimits(1, 0.2, 0.1) == ResultStatus::invalidParameter);
	VHAL_CHECK(limits.SetJointLimits(9, 0.0, 0.1) == ResultStatus::outOfRange);

	Planar iterations;
	const Matrix<4, 4, double> target = Offset(iterations.Forward(Joints(0.1, 0.1, 0.0)), 0.0, 0.01, 0.0);
	ColumnVector<3, double> q = Joints(0.1, 0.1, 0.0);
	VHAL_CHECK(iterations.Solve(target, q, 21) == ResultStatus::outOfRange);
	VHAL_CHECK(q.elements[0] == 0.1);
	VHAL_CHECK(q.elements[1] == 0.1);

	Planar singular;
	VHAL_CHECK(singular.SetDamping(0.0) == ResultStatus::ok);
	ColumnVector<3, double> straight = Joints(0.0, 0.0, 0.0);
	const Matrix<4, 4, double> offTarget = Offset(singular.Forward(straight), 0.0, 0.01, 0.0);
	VHAL_CHECK(singular.Solve(offTarget, straight, 1) == ResultStatus::singular);
	VHAL_CHECK(straight.elements[0] == 0.0);
	VHAL_CHECK(straight.elements[1] == 0.0);
}


// The float form: the same convergence as the double one, with the tolerance of Arm.h (the rounding of float FK on values of order 1
// is about 1e-7, far below 1e-5).
void CheckFloatConverges() {
	PlanarFloat arm;
	ColumnVector<3, float> target{};
	target.elements[0] = 0.1f;
	target.elements[1] = 0.15f;
	const Matrix<4, 4, float> goal = arm.Forward(target);

	ColumnVector<3, float> q{};
	q.elements[0] = 0.11f;
	q.elements[1] = 0.14f;
	const ResultStatus status = arm.Solve(goal, q, 20);
	VHAL_CHECK(status == ResultStatus::ok);

	const Matrix<4, 4, float> reached = arm.Forward(q);
	VHAL_CHECK(std::abs(reached(0, 3) - goal(0, 3)) <= 1e-5f);
	VHAL_CHECK(std::abs(reached(1, 3) - goal(1, 3)) <= 1e-5f);
}


// The owner's largest configuration on a pose from a nearby start. Its joint variables stay within the limits (the prismatic joint is
// limited to 0 to 0.25 m, and the start and the target are inside). The step limit is 0.0318 turn; the starting error is about 0.01 turn
// per joint, so the limit is not reached, and the convergence is inside the builder's 20 steps. No numerical iteration bound is derived
// for the six-joint chain; the check is the design's requirement of convergence within the maximum.
void CheckWristConverges() {
	Wrist arm;
	VHAL_CHECK(arm.SetJointLimits(2, 0.0, 0.25) == ResultStatus::ok);
	VHAL_CHECK(arm.SetDamping(0.05) == ResultStatus::ok);

	ColumnVector<6, double> goal{};
	goal.elements[0] = 0.05;
	goal.elements[1] = -0.05;
	goal.elements[2] = 0.1;
	goal.elements[3] = 0.02;
	goal.elements[4] = 0.03;
	goal.elements[5] = -0.01;
	const Matrix<4, 4, double> target = arm.Forward(goal);

	ColumnVector<6, double> q{};
	q.elements[0] = 0.06;
	q.elements[1] = -0.04;
	q.elements[2] = 0.09;
	q.elements[3] = 0.03;
	q.elements[4] = 0.02;
	q.elements[5] = 0.0;

	const ResultStatus status = arm.Solve(target, q, 20);
	VHAL_CHECK(status == ResultStatus::ok);
	CheckTranslation(arm.Forward(q), target, 1e-5);
}


}


int main() {
	CheckPositionConverges();
	CheckPoseConverges();
	CheckDampingBoundNearSingularity();
	CheckStepLimit();
	CheckJointLimitsHold();
	CheckInitialOutsideLimitsClamped();
	CheckRefusals();
	CheckFloatConverges();
	CheckWristConverges();

	return VhalCheck::Finish("TestArmIk");
}
