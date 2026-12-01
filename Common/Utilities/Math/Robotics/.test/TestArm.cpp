#include <Utilities/Math/Robotics/Arm/Arm.h>
#include <VhalCheck.h>
#include <cmath>
#include <numbers>


// Host tests of the arm's forward kinematics and geometric Jacobian in the modified (Craig) convention, on a planar arm of three
// rows: a first joint at the base, a second joint at a1 = 1 m from it, and a third joint at a2 = 0.5 m from the second. Joint
// variables and angles are in turns (W4): one turn is 2 pi radians, and the Jacobian's angular rows are in turns per unit.
//
// The modified convention puts the last frame's origin on the last joint's axis, so the tip of a planar 2R arm is the origin of the
// third frame, and the third joint at q3 = 0 is the second link. With q3 = 0 the tip is
//   x = a1 cos(2 pi q1) + a2 cos(2 pi (q1 + q2)),  y = a1 sin(2 pi q1) + a2 sin(2 pi (q1 + q2)),
// and the orientation is a rotation about z by 2 pi (q1 + q2) (Spong, Hutchinson and Vidyasagar 2006, ch. 3; Craig 2005, ch. 3).


namespace {


constexpr double kTurn = 2.0 * std::numbers::pi;


using Planar = Robotics::Arm<+[] {
	return Robotics::ArmBuilder<double>()
		.Modified()
		.Revolute(0.0, 0.0, 0.0, 0.0)
		.Revolute(1.0, 0.0, 0.0, 0.0)
		.Revolute(0.5, 0.0, 0.0, 0.0);
}>;


using PlanarFloat = Robotics::Arm<+[] {
	return Robotics::ArmBuilder<float>()
		.Modified()
		.Revolute(0.0f, 0.0f, 0.0f, 0.0f)
		.Revolute(1.0f, 0.0f, 0.0f, 0.0f)
		.Revolute(0.5f, 0.0f, 0.0f, 0.0f);
}>;


// The joint variables of the planar arm: q1 and q2 in turns, q3 = 0.
ColumnVector<3, double> PlanarJoints(double q1, double q2) {
	ColumnVector<3, double> q{};
	q.elements[0] = q1;
	q.elements[1] = q2;
	q.elements[2] = 0.0;
	return q;
}


// The closed-form tip of the planar arm, from the equations of the header comment.
double TipX(double q1, double q2) {
	return std::cos(kTurn * q1) + 0.5 * std::cos(kTurn * (q1 + q2));
}


double TipY(double q1, double q2) {
	return std::sin(kTurn * q1) + 0.5 * std::sin(kTurn * (q1 + q2));
}


// Checks the homogeneous pose against the planar closed form: the translation and the rotation about z by 2 pi (q1 + q2).
void CheckPlanarPose(const Matrix<4, 4, double>& pose, double q1, double q2, double tolerance) {
	VHAL_CHECK_NEAR(pose(0, 3), TipX(q1, q2), tolerance);
	VHAL_CHECK_NEAR(pose(1, 3), TipY(q1, q2), tolerance);
	VHAL_CHECK_NEAR(pose(2, 3), 0.0, tolerance);
	VHAL_CHECK_NEAR(pose(0, 0), std::cos(kTurn * (q1 + q2)), tolerance);
	VHAL_CHECK_NEAR(pose(1, 0), std::sin(kTurn * (q1 + q2)), tolerance);
	VHAL_CHECK_NEAR(pose(0, 1), -std::sin(kTurn * (q1 + q2)), tolerance);
	VHAL_CHECK_NEAR(pose(1, 1), std::cos(kTurn * (q1 + q2)), tolerance);
	VHAL_CHECK_NEAR(pose(2, 2), 1.0, tolerance);
	VHAL_CHECK_NEAR(pose(3, 3), 1.0, 0.0);
	VHAL_CHECK_NEAR(pose(3, 0), 0.0, 0.0);
}


// Derivation of the values (no run has been made when they are written). At q = 0 every turn angle is zero, so every rotation is the
// identity: the first frame is the base, the second is at (1, 0, 0) from it, and the third at (1 + 0.5, 0, 0). The tip is (1.5, 0, 0)
// with the identity rotation.
void CheckAtZero() {
	Planar arm;
	const ColumnVector<3, double> q = PlanarJoints(0.0, 0.0);
	const Matrix<4, 4, double> pose = arm.Forward(q);

	VHAL_CHECK_NEAR(pose(0, 3), 1.5, 1e-15);
	VHAL_CHECK_NEAR(pose(1, 3), 0.0, 1e-15);
	VHAL_CHECK_NEAR(pose(2, 3), 0.0, 1e-15);
	VHAL_CHECK_NEAR(pose(0, 0), 1.0, 1e-15);
	VHAL_CHECK_NEAR(pose(1, 1), 1.0, 1e-15);
	VHAL_CHECK_NEAR(pose(2, 2), 1.0, 1e-15);
	VHAL_CHECK_NEAR(pose(0, 1), 0.0, 1e-15);
	VHAL_CHECK_NEAR(pose(1, 0), 0.0, 1e-15);
}


// The closed form at a generic configuration, double: the tolerance is the rounding of a few operations on values of order 1, below
// 1e-14 for double, so 1e-12 is the bound.
void CheckClosedFormDouble() {
	Planar arm;
	const double q1 = 0.1;
	const double q2 = 0.2;
	const Matrix<4, 4, double> pose = arm.Forward(PlanarJoints(q1, q2));

	CheckPlanarPose(pose, q1, q2, 1e-12);
}


// The same arm in float: the bound is 1e-6, the rounding of the float trigonometry and of the products on values up to 1.5.
void CheckClosedFormFloat() {
	PlanarFloat arm;
	ColumnVector<3, float> q{};
	q.elements[0] = 0.1f;
	q.elements[1] = 0.2f;
	const Matrix<4, 4, float> pose = arm.Forward(q);

	VHAL_CHECK_NEAR(pose(0, 3), TipX(0.1, 0.2), 1e-6);
	VHAL_CHECK_NEAR(pose(1, 3), TipY(0.1, 0.2), 1e-6);
	VHAL_CHECK_NEAR(pose(0, 0), std::cos(kTurn * 0.3), 1e-6);
	VHAL_CHECK_NEAR(pose(1, 0), std::sin(kTurn * 0.3), 1e-6);
}


// The base joint turns the whole arm: at q1 = 1/4 turn and q2 = 0 the pose is the base rotation by 90 degrees of the pose at q = 0.
// The tip at q = 0 is (1.5, 0, 0), so the tip is (0, 1.5, 0) with the rotation rotated to 90 degrees about z. The closed form agrees.
void CheckBaseRotation() {
	Planar arm;
	const Matrix<4, 4, double> pose = arm.Forward(PlanarJoints(0.25, 0.0));

	VHAL_CHECK_NEAR(pose(0, 3), 0.0, 1e-12);
	VHAL_CHECK_NEAR(pose(1, 3), 1.5, 1e-12);
	VHAL_CHECK_NEAR(pose(0, 0), 0.0, 1e-12);
	VHAL_CHECK_NEAR(pose(1, 0), 1.0, 1e-12);
	CheckPlanarPose(pose, 0.25, 0.0, 1e-12);
}


// The Jacobian against the closed-form derivatives of the tip (the translation rows), at q = (0.1, 0.2, 0). A turn of a revolute
// joint moves the tip by 2 pi times the derivative in radians, so the linear rows carry the factor 2 pi. The angular rows are the
// joint axes in turns per turn: each joint turns about z, so the angular column is (0, 0, 1). The third joint's axis passes through
// the tip (the tip is the origin of the third frame), so its linear column is zero.
void CheckJacobianClosedForm() {
	Planar arm;
	const double q1 = 0.1;
	const double q2 = 0.2;
	const Matrix<6, 3, double> jacobian = arm.Jacobian(PlanarJoints(q1, q2));

	const double sum = kTurn * (q1 + q2);
	const double first = kTurn * q1;

	VHAL_CHECK_NEAR(jacobian(0, 0), -kTurn * (std::sin(first) + 0.5 * std::sin(sum)), 1e-12);
	VHAL_CHECK_NEAR(jacobian(1, 0), kTurn * (std::cos(first) + 0.5 * std::cos(sum)), 1e-12);
	VHAL_CHECK_NEAR(jacobian(2, 0), 0.0, 1e-12);
	VHAL_CHECK_NEAR(jacobian(0, 1), -kTurn * 0.5 * std::sin(sum), 1e-12);
	VHAL_CHECK_NEAR(jacobian(1, 1), kTurn * 0.5 * std::cos(sum), 1e-12);
	VHAL_CHECK_NEAR(jacobian(2, 1), 0.0, 1e-12);
	VHAL_CHECK_NEAR(jacobian(0, 2), 0.0, 1e-12);
	VHAL_CHECK_NEAR(jacobian(1, 2), 0.0, 1e-12);
	VHAL_CHECK_NEAR(jacobian(2, 2), 0.0, 1e-12);

	for (std::size_t joint = 0; joint < 3; joint++) {
		VHAL_CHECK_NEAR(jacobian(3, joint), 0.0, 1e-15);
		VHAL_CHECK_NEAR(jacobian(4, joint), 0.0, 1e-15);
		VHAL_CHECK_NEAR(jacobian(5, joint), 1.0, 1e-15);
	}
}


// The Jacobian against central differences of the forward kinematics, double, at q = (0.1, 0.2, 0), with step h = 1e-5 turns.
//
// Bound (derived before the run). The central difference (f(q + h e) - f(q - h e)) / (2h) has the truncation error h^2 f''' / 6,
// where f''' is the third derivative of a tip coordinate in turns. Each coordinate is a sum of a1 cos and a2 sin terms of 2 pi times
// the joint variable, so |f'''| <= (2 pi)^3 (a1 + a2) = 248.05 * 1.5 = 372.1. The truncation term is at most 372.1 h^2 / 6 =
// 6.2e-9. The rounding term is about 2 eps max|f| / (2h) = 2 * 2.2e-16 * 1.5 / 2e-5 = 3.3e-11 (eps is the double epsilon). The sum is
// below 6.3e-9, so the bound is 1e-8. It is not widened.
void CheckJacobianCentralDifference() {
	Planar arm;
	const double q1 = 0.1;
	const double q2 = 0.2;
	const double step = 1e-5;
	const double bound = 1e-8;
	const Matrix<6, 3, double> jacobian = arm.Jacobian(PlanarJoints(q1, q2));

	for (std::size_t joint = 0; joint < 3; joint++) {
		ColumnVector<3, double> plus = PlanarJoints(q1, q2);
		ColumnVector<3, double> minus = PlanarJoints(q1, q2);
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


// The same closed-form check in float: the Jacobian's linear rows carry the 2 pi factor in float (the rounding of 2 pi and of the
// products), so the bound is 1e-5.
void CheckJacobianFloat() {
	PlanarFloat arm;
	ColumnVector<3, float> q{};
	q.elements[0] = 0.1f;
	q.elements[1] = 0.2f;
	const Matrix<6, 3, float> jacobian = arm.Jacobian(q);

	VHAL_CHECK_NEAR(jacobian(0, 0), static_cast<float>(-kTurn * (std::sin(kTurn * 0.1) + 0.5 * std::sin(kTurn * 0.3))), 1e-5);
	VHAL_CHECK_NEAR(jacobian(1, 1), static_cast<float>(kTurn * 0.5 * std::cos(kTurn * 0.3)), 1e-5);
	VHAL_CHECK_NEAR(jacobian(5, 2), 1.0f, 0.0f);
}


}


int main() {
	CheckAtZero();
	CheckClosedFormDouble();
	CheckClosedFormFloat();
	CheckBaseRotation();
	CheckJacobianClosedForm();
	CheckJacobianCentralDifference();
	CheckJacobianFloat();

	return VhalCheck::Finish("TestArm");
}
