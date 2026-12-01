#include <Utilities/Math/Robotics/Arm/Arm.h>
#include <VhalCheck.h>
#include <cmath>
#include <numbers>


// Host tests of the standard (distal) Denavit-Hartenberg convention of the arm: T_i = Rz(theta + q) Tz(d) Tx(a) Rx(alpha), the joint's
// axis is the z axis of the frame before the joint (Kuchenbecker 2012, MEAM 520 Lecture 5, University of Pennsylvania, p. 15, the
// transform, and p. 14, the four parameters; the convention is Denavit and Hartenberg 1955). Joint variables and angles are in turns,
// one turn is 2 pi radians. The Jacobian is the one of Arm.h, with the axis of joint i taken from the frame before the joint.
//
// The regrouping that relates the two conventions is derived in this track: Tx(a) and Rx(alpha) about the same x axis commute, so the
// standard product S_1 ... S_N, with S_i = Rz(theta_i + q_i) Tz(d_i) Tx(a_i) Rx(alpha_i), is the modified product of N + 1 rows:
//   M_1 = Rz(theta_1 + q_1) Tz(d_1),          (a = 0, alpha = 0, d = d_1, theta = theta_1)
//   M_j = Rx(alpha_{j-1}) Tx(a_{j-1}) Rz(theta_j + q_j) Tz(d_j),  for j = 2 .. N,
//   M_{N+1} = Rx(alpha_N) Tx(a_N),            (a = a_N, alpha = alpha_N, d = 0, theta = 0, with its variable fixed at 0).
// So a standard chain equals the modified table of this regrouping at the same variables, with the last variable at zero, in both
// the pose and the joint axes (the same lines and the same tip, so the first N Jacobian columns agree too).


namespace {


constexpr double kTurn = 2.0 * std::numbers::pi;


// Two revolute joints, a = 1 m each, all other parameters zero: the standard planar arm of the wave-2 owner page.
using StandardPlanar = Robotics::Arm<+[] {
	return Robotics::ArmBuilder<double>()
		.Standard()
		.Revolute(1.0, 0.0, 0.0, 0.0)
		.Revolute(1.0, 0.0, 0.0, 0.0);
}>;


// The same planar arm in the modified convention: its last frame is on the last joint axis, so it needs a third row.
using ModifiedPlanar = Robotics::Arm<+[] {
	return Robotics::ArmBuilder<double>()
		.Modified()
		.Revolute(0.0, 0.0, 0.0, 0.0)
		.Revolute(1.0, 0.0, 0.0, 0.0)
		.Revolute(1.0, 0.0, 0.0, 0.0);
}>;


// The three standard rows of the regrouping check: (a, alpha, d, theta) in metres and turns.
using StandardChain = Robotics::Arm<+[] {
	return Robotics::ArmBuilder<double>()
		.Standard()
		.Revolute(0.5, 0.3, 0.2, 0.1)
		.Revolute(0.4, -0.15, 0.1, 0.05)
		.Revolute(0.3, 0.05, 0.25, -0.2);
}>;


// The same chain in the modified convention, regrouped: four rows, the last one's variable fixed at zero.
using RegroupedChain = Robotics::Arm<+[] {
	return Robotics::ArmBuilder<double>()
		.Modified()
		.Revolute(0.0, 0.0, 0.2, 0.1)
		.Revolute(0.5, 0.3, 0.1, 0.05)
		.Revolute(0.4, -0.15, 0.25, -0.2)
		.Revolute(0.3, 0.05, 0.0, 0.0);
}>;


// One standard row at q = 0: a = 0.5, alpha = 0.3 turns, d = 0.2, theta = 0.1 turns. Derivation from the transform (the matrix of
// Kuchenbecker, p. 15, with the angles in radians): the origin is Rz(theta) (a, 0, d) = (a cos theta, a sin theta, d) and the rotation is
// Rz(theta) Rx(alpha), with entries (0, 1) = -sin(theta) cos(alpha), (2, 1) = sin(alpha), (1, 2) = -cos(theta) sin(alpha).
using StandardRow = Robotics::Arm<+[] {
	return Robotics::ArmBuilder<double>()
		.Standard()
		.Revolute(0.5, 0.3, 0.2, 0.1);
}>;


ColumnVector<2, double> Two(double q1, double q2) {
	ColumnVector<2, double> q{};
	q.elements[0] = q1;
	q.elements[1] = q2;
	return q;
}


// The closed form of the standard planar arm (a1 = a2 = 1): the tip is (cos(phi1) + cos(phi1 + phi2), sin(phi1) + sin(phi1 + phi2)) with
// phi = 2 pi q, and the rotation is Rz(phi1 + phi2). The check is to rounding, 1e-12 in double.
void CheckStandardPlanarClosedForm() {
	StandardPlanar arm;
	const double q1 = 0.1;
	const double q2 = 0.2;
	const Matrix<4, 4, double> pose = arm.Forward(Two(q1, q2));
	const double phi1 = kTurn * q1;
	const double sum = kTurn * (q1 + q2);

	VHAL_CHECK(std::abs(pose(0, 3) - (std::cos(phi1) + std::cos(sum))) <= 1e-12);
	VHAL_CHECK(std::abs(pose(1, 3) - (std::sin(phi1) + std::sin(sum))) <= 1e-12);
	VHAL_CHECK(std::abs(pose(2, 3)) <= 1e-12);
	VHAL_CHECK(std::abs(pose(0, 0) - std::cos(sum)) <= 1e-12);
	VHAL_CHECK(std::abs(pose(1, 0) - std::sin(sum)) <= 1e-12);
}


// The same tip in the modified convention with the third row (the closed form of TestArm), so both conventions reproduce the planar
// tip of the closed form.
void CheckModifiedPlanarClosedForm() {
	ModifiedPlanar arm;
	const double q1 = 0.1;
	const double q2 = 0.2;
	ColumnVector<3, double> q{};
	q.elements[0] = q1;
	q.elements[1] = q2;
	const Matrix<4, 4, double> pose = arm.Forward(q);
	const double phi1 = kTurn * q1;
	const double sum = kTurn * (q1 + q2);

	VHAL_CHECK(std::abs(pose(0, 3) - (std::cos(phi1) + std::cos(sum))) <= 1e-12);
	VHAL_CHECK(std::abs(pose(1, 3) - (std::sin(phi1) + std::sin(sum))) <= 1e-12);
}


// One standard row at q = 0, against the matrix of the transform by hand (the derivation in the constant's comment).
void CheckSingleRowMatrix() {
	StandardRow arm;
	ColumnVector<1, double> q{};
	const Matrix<4, 4, double> pose = arm.Forward(q);
	const double theta = kTurn * 0.1;
	const double alpha = kTurn * 0.3;

	VHAL_CHECK(std::abs(pose(0, 3) - 0.5 * std::cos(theta)) <= 1e-12);
	VHAL_CHECK(std::abs(pose(1, 3) - 0.5 * std::sin(theta)) <= 1e-12);
	VHAL_CHECK(std::abs(pose(2, 3) - 0.2) <= 1e-12);
	VHAL_CHECK(std::abs(pose(0, 1) + std::sin(theta) * std::cos(alpha)) <= 1e-12);
	VHAL_CHECK(std::abs(pose(2, 1) - std::sin(alpha)) <= 1e-12);
	VHAL_CHECK(std::abs(pose(1, 2) + std::cos(theta) * std::sin(alpha)) <= 1e-12);
	VHAL_CHECK(std::abs(pose(0, 0) - std::cos(theta)) <= 1e-12);
	VHAL_CHECK(std::abs(pose(1, 0) - std::sin(theta)) <= 1e-12);
}


// The same chain in both tables: the pose at a configuration equals the regrouped modified pose, with the last variable at zero, to
// rounding (1e-12 in double; the products are of values of order 1 over three rows).
void CheckRegroupedPose() {
	StandardChain standard;
	RegroupedChain regrouped;
	ColumnVector<3, double> q{};
	q.elements[0] = 0.3;
	q.elements[1] = -0.1;
	q.elements[2] = 0.2;
	ColumnVector<4, double> fourth{};
	fourth.elements[0] = 0.3;
	fourth.elements[1] = -0.1;
	fourth.elements[2] = 0.2;
	fourth.elements[3] = 0.0;

	const Matrix<4, 4, double> pose = standard.Forward(q);
	const Matrix<4, 4, double> other = regrouped.Forward(fourth);
	for (std::size_t row = 0; row < 4; row++) {
		for (std::size_t column = 0; column < 4; column++) {
			VHAL_CHECK(std::abs(pose(row, column) - other(row, column)) <= 1e-12);
		}
	}
}


// The Jacobian of the chain in both tables: the first three columns agree, since the joint axes are the same lines in the base frame and
// the linear column is the same cross product with any point on the line. Bound 1e-12, as for the pose.
void CheckRegroupedJacobian() {
	StandardChain standard;
	RegroupedChain regrouped;
	ColumnVector<3, double> q{};
	q.elements[0] = 0.3;
	q.elements[1] = -0.1;
	q.elements[2] = 0.2;
	ColumnVector<4, double> fourth{};
	fourth.elements[0] = 0.3;
	fourth.elements[1] = -0.1;
	fourth.elements[2] = 0.2;
	fourth.elements[3] = 0.0;

	const Matrix<6, 3, double> jacobian = standard.Jacobian(q);
	const Matrix<6, 4, double> other = regrouped.Jacobian(fourth);
	for (std::size_t row = 0; row < 6; row++) {
		for (std::size_t column = 0; column < 3; column++) {
			VHAL_CHECK(std::abs(jacobian(row, column) - other(row, column)) <= 1e-12);
		}
	}
}


}


int main() {
	CheckStandardPlanarClosedForm();
	CheckModifiedPlanarClosedForm();
	CheckSingleRowMatrix();
	CheckRegroupedPose();
	CheckRegroupedJacobian();

	return VhalCheck::Finish("TestArmStandard");
}
