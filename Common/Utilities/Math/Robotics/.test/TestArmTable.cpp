#include <Utilities/Math/Robotics/Arm/Arm.h>
#include <VhalCheck.h>
#include <cmath>
#include <numbers>


// Host tests of the six-joint arm of Armstrong, Khatib and Burdick (1986), Table A1: the modified Denavit-Hartenberg parameters of the
// arm, read from the paper (the table is an image of its page 516, read at 300 dpi; the values are facts of the paper, cited here, and
// no text of the paper is copied). The table's angles are in degrees: each is converted to turns (90 degrees is a quarter turn), and
// the joint variables are in turns.
//
// Row i of Table A1 gives alpha_{i-1} (degrees), theta_i, a_{i-1} (metres) and d_i (metres):
//   row 1: alpha_0 =    0,  a_0 = 0,       d_1 =  0
//   row 2: alpha_1 =  -90,  a_1 = 0,       d_2 =  0.2435
//   row 3: alpha_2 =    0,  a_2 = 0.4318,  d_3 = -0.0934
//   row 4: alpha_3 =   90,  a_3 = -0.0203, d_4 =  0.4331
//   row 5: alpha_4 =  -90,  a_4 = 0,       d_5 =  0
//   row 6: alpha_5 =   90,  a_5 = 0,       d_6 =  0
// The table has no joint offsets (theta_i = q_i). The paper gives no end-effector pose and no joint limit, so the values below are
// derived by hand from the table (the derivations are in the comments) and no limit is used.
//
// The test's own computation: the six transforms in the modified convention, Rx(alpha) Tx(a) Rz(theta) Tz(d), product in order.


namespace {


constexpr double kTurn = 2.0 * std::numbers::pi;


using Table = Robotics::Arm<+[] {
	return Robotics::ArmBuilder<double>()
		.Modified()
		.Revolute(0.0, 0.0, 0.0, 0.0)
		.Revolute(0.0, -0.25, 0.2435, 0.0)
		.Revolute(0.4318, 0.0, -0.0934, 0.0)
		.Revolute(-0.0203, 0.25, 0.4331, 0.0)
		.Revolute(0.0, -0.25, 0.0, 0.0)
		.Revolute(0.0, 0.25, 0.0, 0.0);
}>;


// The first two rows (the frame of joint 2) and the first four rows (the wrist centre, the origin of frame 4), as prefixes of the table.
using FirstTwo = Robotics::Arm<+[] {
	return Robotics::ArmBuilder<double>()
		.Modified()
		.Revolute(0.0, 0.0, 0.0, 0.0)
		.Revolute(0.0, -0.25, 0.2435, 0.0);
}>;


using FirstFour = Robotics::Arm<+[] {
	return Robotics::ArmBuilder<double>()
		.Modified()
		.Revolute(0.0, 0.0, 0.0, 0.0)
		.Revolute(0.0, -0.25, 0.2435, 0.0)
		.Revolute(0.4318, 0.0, -0.0934, 0.0)
		.Revolute(-0.0203, 0.25, 0.4331, 0.0);
}>;


ColumnVector<6, double> Joints(double q1, double q2) {
	ColumnVector<6, double> q{};
	q.elements[0] = q1;
	q.elements[1] = q2;
	return q;
}


ColumnVector<2, double> PrefixJoints(double q1) {
	ColumnVector<2, double> q{};
	q.elements[0] = q1;
	return q;
}


ColumnVector<4, double> PrefixFour(double q1) {
	ColumnVector<4, double> q{};
	q.elements[0] = q1;
	return q;
}


// Derivation at q = 0 (no run has been made when this is written). With theta = 0 the transform of a row is Rx(alpha) Tx(a) Tz(d): its
// rotation is Rx(alpha) and its origin, in the previous frame, is Rx(alpha) (a, 0, d). Accumulate the frames from the base:
//   frame 2 (rows 1 and 2): rotation Rx(-90), origin (0, 0.2435, 0), since Rx(-90) (0, 0, 0.2435) = (0, 0.2435, 0).
//   frame 3 (row 3): the row is Tx(0.4318) Tz(-0.0934) in frame 2 with alpha_2 = 0. In the base it is Rx(-90) (0.4318, 0, -0.0934)
//     = (0.4318, -0.0934, 0), so the origin is (0.4318, 0.1501, 0), and the rotation is still Rx(-90).
//   frame 4 (row 4): the row is Rx(90) Tx(-0.0203) Tz(0.4331) in frame 3, so its origin in frame 3 is (-0.0203, -0.4331, 0), and its
//     rotation in frame 3 is Rx(90). In the base the origin is (0.4318, 0.1501, 0) + Rx(-90) (-0.0203, -0.4331, 0) =
//     (0.4318, 0.1501, 0) + (-0.0203, 0, 0.4331) = (0.4115, 0.1501, 0.4331), and the rotation is Rx(-90) Rx(90) = I.
//   frame 5 (row 5): frame 4 has rotation I, so frame 5 has rotation Rx(-90), with the same origin (a_4 = d_5 = 0).
//   frame 6 (row 6): rotation Rx(-90) Rx(90) = I, the same origin, since a_5 = d_6 = 0.
// So the last frame is at (0.4115, 0.1501, 0.4331) with the identity rotation.
void CheckAtZero() {
	Table arm;
	const Matrix<4, 4, double> pose = arm.Forward(Joints(0.0, 0.0));

	VHAL_CHECK_NEAR(pose(0, 3), 0.4115, 1e-12);
	VHAL_CHECK_NEAR(pose(1, 3), 0.1501, 1e-12);
	VHAL_CHECK_NEAR(pose(2, 3), 0.4331, 1e-12);
	VHAL_CHECK_NEAR(pose(0, 0), 1.0, 1e-12);
	VHAL_CHECK_NEAR(pose(1, 1), 1.0, 1e-12);
	VHAL_CHECK_NEAR(pose(2, 2), 1.0, 1e-12);
	VHAL_CHECK_NEAR(pose(0, 1), 0.0, 1e-12);
	VHAL_CHECK_NEAR(pose(0, 2), 0.0, 1e-12);
	VHAL_CHECK_NEAR(pose(1, 2), 0.0, 1e-12);
	VHAL_CHECK_NEAR(pose(2, 0), 0.0, 1e-12);
	VHAL_CHECK_NEAR(pose(2, 1), 0.0, 1e-12);
	VHAL_CHECK_NEAR(pose(1, 0), 0.0, 1e-12);
}


// Derivation at q1 = 1/4 turn (90 degrees) and the others zero. Joint 1 rotates the whole arm about the base z axis, and the rest of
// the chain is unchanged in its own frame, so the pose is Rz(90 degrees) times the pose at q = 0: the origin (0.4115, 0.1501, 0.4331)
// becomes (-0.1501, 0.4115, 0.4331), and the rotation Rz(90 degrees) = [[0, -1, 0], [1, 0, 0], [0, 0, 1]].
void CheckQuarterTurnOfBase() {
	Table arm;
	const Matrix<4, 4, double> pose = arm.Forward(Joints(0.25, 0.0));

	VHAL_CHECK_NEAR(pose(0, 3), -0.1501, 1e-12);
	VHAL_CHECK_NEAR(pose(1, 3), 0.4115, 1e-12);
	VHAL_CHECK_NEAR(pose(2, 3), 0.4331, 1e-12);
	VHAL_CHECK_NEAR(pose(0, 0), 0.0, 1e-12);
	VHAL_CHECK_NEAR(pose(0, 1), -1.0, 1e-12);
	VHAL_CHECK_NEAR(pose(1, 0), 1.0, 1e-12);
	VHAL_CHECK_NEAR(pose(1, 1), 0.0, 1e-12);
	VHAL_CHECK_NEAR(pose(2, 2), 1.0, 1e-12);
}


// A geometric check that needs no derivation of the pose: the wrist centre (the origin of frame 4, on the axes of joints 4 to 6) is
// at the same distance from the axis of joint 2 at two configurations that differ only in q1. The axis of joint 2 is the line through
// the origin of frame 2 along its z axis, and the distance of a point p from it is |(p - o) x z|. A rotation about the base z axis
// moves the wrist centre and the axis together, so the distance is unchanged.
//
// Derived value at q = 0: the frame 2 origin is (0, 0.2435, 0) and its z axis is (0, 1, 0), so the distance of the wrist centre
// (0.4115, 0.1501, 0.4331) is sqrt(0.4115^2 + 0.4331^2) = 0.59741 m. The test checks the value at q1 = 0 against it and the value at
// q1 = 1/4 turn against the value at q1 = 0.
void CheckWristDistanceFromSecondAxis() {
	FirstTwo axis;
	FirstFour wrist;

	auto distanceAt = [&](double q1) -> double {
		const Matrix<4, 4, double> frameTwo = axis.Forward(PrefixJoints(q1));
		const Matrix<4, 4, double> frameFour = wrist.Forward(PrefixFour(q1));
		const double rx = frameFour(0, 3) - frameTwo(0, 3);
		const double ry = frameFour(1, 3) - frameTwo(1, 3);
		const double rz = frameFour(2, 3) - frameTwo(2, 3);
		const double zx = frameTwo(0, 2);
		const double zy = frameTwo(1, 2);
		const double zz = frameTwo(2, 2);
		const double cx = ry * zz - rz * zy;
		const double cy = rz * zx - rx * zz;
		const double cz = rx * zy - ry * zx;
		return std::sqrt(cx * cx + cy * cy + cz * cz);
	};

	const double atZero = distanceAt(0.0);
	const double quarter = distanceAt(0.25);

	VHAL_CHECK_NEAR(atZero, std::sqrt(0.4115 * 0.4115 + 0.4331 * 0.4331), 1e-12);
	VHAL_CHECK_NEAR(quarter, atZero, 1e-12);
}


// The Jacobian against central differences of the forward kinematics, double, at a generic configuration q = (0.1, -0.05, 0.02, 0.03,
// -0.04, 0.05) turns, with step h = 1e-5 turns for each joint.
//
// Bound (derived before the run). For one joint, the tip moves on a circle about the joint axis, and the derivative of the tip with
// respect to the joint angle in radians has length |tip - origin of the joint| projected on the plane normal to the axis, which is at
// most the reach of the arm: the sum of the link lengths |a| + |d| = 0.4318 + 0.2435 + 0.0934 + 0.4331 + 0.0203 = 1.2221 m, so each
// third derivative in turns is at most (2 pi)^3 * 1.2221 = 303.1. The central difference has the truncation error h^2 f''' / 6 <=
// 1e-10 * 303.1 / 6 = 5.1e-9. The rounding term is about 2 eps max|f| / (2h) = 2 * 2.2e-16 * 1.3 / 2e-5 = 2.9e-11 (the largest
// coordinate of the tip is below 1.3 m in this configuration). The sum is below 5.2e-9, so the bound is 1e-8. It is not widened.
void CheckJacobianCentralDifference() {
	Table arm;
	const ColumnVector<6, double> q = [] {
		ColumnVector<6, double> value{};
		value.elements[0] = 0.1;
		value.elements[1] = -0.05;
		value.elements[2] = 0.02;
		value.elements[3] = 0.03;
		value.elements[4] = -0.04;
		value.elements[5] = 0.05;
		return value;
	}();
	const double step = 1e-5;
	const double bound = 1e-8;
	const Matrix<6, 6, double> jacobian = arm.Jacobian(q);

	for (std::size_t joint = 0; joint < 6; joint++) {
		ColumnVector<6, double> plus = q;
		ColumnVector<6, double> minus = q;
		plus.elements[joint] += step;
		minus.elements[joint] -= step;

		const Matrix<4, 4, double> forward = arm.Forward(plus);
		const Matrix<4, 4, double> backward = arm.Forward(minus);
		for (std::size_t row = 0; row < 3; row++) {
			const double difference = (forward(row, 3) - backward(row, 3)) / (2.0 * step);
			VHAL_CHECK(std::abs(difference - jacobian(row, joint)) <= bound);
		}
	}
}


}


int main() {
	CheckAtZero();
	CheckQuarterTurnOfBase();
	CheckWristDistanceFromSecondAxis();
	CheckJacobianCentralDifference();

	return VhalCheck::Finish("TestArmTable");
}
