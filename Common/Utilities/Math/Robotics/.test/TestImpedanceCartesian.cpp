#include <Utilities/Math/Robotics/Arm/Arm.h>
#include <Utilities/Math/Robotics/Control/Impedance.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <cmath>
#include <numbers>


// Host tests of the Cartesian impedance: the same law as the axis form on each of the three position axes of the tip, mapped to the
// joint torques by the transpose of the arm's linear Jacobian (tau = J_v^T F; Siciliano, Sciavicco, Villani and Oriolo 2009, ch. 3 and
// ch. 8, the operational-space mapping of a force). The arm is the planar three-row arm of TestArm (the modified convention): a1 = 1 m,
// a2 = 0.5 m. Joint variables are in turns, the Jacobian's linear rows in metres per turn, so the torque is in newton metres per turn
// (the conjugate of a turn-valued joint variable) and the velocity of the tip is J_v times the joint velocity in turns per second.
//
// The references are chosen so the expected force is written by hand from the law: F_k = M_d a_k - B_d (v_k - v_d,k) - K_d (p_k - p_d,k),
// with M_d = 2, B_d = 40, K_d = 400 and a force limit of 30 N on each axis, per axis. The expected torques use the closed form of the
// Jacobian (the same as TestArm), not the arm's own Jacobian, so the mapping is checked independently of the arm's code.


namespace {


constexpr double kTurn = 2.0 * std::numbers::pi;


using Planar = Robotics::Arm<+[] {
	return Robotics::ArmBuilder<float>()
		.Modified()
		.Revolute(0.0f, 0.0f, 0.0f, 0.0f)
		.Revolute(1.0f, 0.0f, 0.0f, 0.0f)
		.Revolute(0.5f, 0.0f, 0.0f, 0.0f);
}>;


using CartesianControl = Robotics::Impedance<+[] {
	return Robotics::ImpedanceBuilder<float>()
		.Impedance()
		.Cartesian<Planar>()
		.Mass(2.0f)
		.Damping(40.0f)
		.Stiffness(400.0f)
		.Saturation(30.0f);
}>;


using UnlimitedControl = Robotics::Impedance<+[] {
	return Robotics::ImpedanceBuilder<float>()
		.Impedance()
		.Cartesian<Planar>()
		.Mass(2.0f)
		.Damping(40.0f)
		.Stiffness(400.0f);
}>;


ColumnVector<3, float> Joints(float q1, float q2) {
	ColumnVector<3, float> q{};
	q.elements[0] = q1;
	q.elements[1] = q2;
	q.elements[2] = 0.0f;
	return q;
}


// The tip of the planar arm at (q1, q2) as a position, the closed form of TestArm, rounded to float.
ColumnVector<3, float> TipPosition(double q1, double q2, double offsetX) {
	ColumnVector<3, float> tip{};
	tip.elements[0] = static_cast<float>(std::cos(kTurn * q1) + 0.5 * std::cos(kTurn * (q1 + q2)) + offsetX);
	tip.elements[1] = static_cast<float>(std::sin(kTurn * q1) + 0.5 * std::sin(kTurn * (q1 + q2)));
	tip.elements[2] = 0.0f;
	return tip;
}


// The linear Jacobian J_v of the planar arm at (q1, q2), rows x and y, columns the first two joints (the third column is zero, the
// third joint's axis passes through the tip). The closed form of TestArm.
void LinearJacobian(double q1, double q2, double jacobian[2][2]) {
	const double sum = kTurn * (q1 + q2);
	const double first = kTurn * q1;
	jacobian[0][0] = -kTurn * (std::sin(first) + 0.5 * std::sin(sum));
	jacobian[1][0] = kTurn * (std::cos(first) + 0.5 * std::cos(sum));
	jacobian[0][1] = -kTurn * 0.5 * std::sin(sum);
	jacobian[1][1] = kTurn * 0.5 * std::cos(sum);
}


// The torque of the closed form for a force (fx, fy, 0): tau_i = sum over the axes of J_v(axis, i) F_axis, for the first two joints. The
// third joint's torque is zero (its column is zero).
void TorqueFromForce(double q1, double q2, double fx, double fy, double torque[2]) {
	double jacobian[2][2] = {};
	LinearJacobian(q1, q2, jacobian);
	torque[0] = jacobian[0][0] * fx + jacobian[1][0] * fy;
	torque[1] = jacobian[0][1] * fx + jacobian[1][1] * fy;
}


// Checks the two first torques against the expected values to the tolerance, and the third (zero column) is exactly zero.
void CheckTorque(const ColumnVector<3, float>& torque, const double expected[2], double tolerance) {
	VHAL_CHECK(std::abs(torque.elements[0] - expected[0]) <= tolerance);
	VHAL_CHECK(std::abs(torque.elements[1] - expected[1]) <= tolerance);
	VHAL_CHECK(torque.elements[2] == 0.0f);
}


// The zero-error case: the reference is the tip, no velocity, and a reference acceleration of (1, 0, 0) m/s^2. The law gives
// F = (M_d * 1, 0, 0) = (2, 0, 0) N, and tau = J_v^T (2, 0, 0). The tolerance 1e-3 N m per turn covers the float rounding of the reference
// position: a 1e-7 m difference gives K_d times it, 4e-5 N, which the Jacobian (about 9 at this configuration) maps to below 4e-4.
void CheckZeroErrorIsMassTerm() {
	CartesianControl control;
	const ColumnVector<3, float> q = Joints(0.1f, 0.15f);
	const ColumnVector<3, float> jointVelocity{};
	const ColumnVector<3, float> reference = TipPosition(0.1, 0.15, 0.0);
	ColumnVector<3, float> acceleration{};
	acceleration.elements[0] = 1.0f;
	const ColumnVector<3, float> velocity{};

	Planar arm;
	const ColumnVector<3, float> torque = control.Torque(arm, q, jointVelocity, reference, velocity, acceleration);

	double expected[2] = {};
	TorqueFromForce(0.1, 0.15, 2.0, 0.0, expected);
	CheckTorque(torque, expected, 1e-3);
}


// The damping term acts on the tip's velocity J_v qdot, not on the joint velocity. The joint velocity is (0.2, 0, 0) turns per second at
// (0.1, 0.15): the tip moves at v = J_v (0.2, 0) metres per second, with the closed form of J_v. The reference is the tip (no position
// error), with no velocity and no acceleration. Then F = -B_d v = -40 v, and tau = J_v^T F. The forces are about 55 N and -41 N, above the
// 30 N limit of CartesianControl, so this case uses the unlimited form (the limit is checked on its own below). The torques are about 580
// N m per turn; the float rounding of the chain is a few times 1.2e-7 relative, so below 3e-4, and the tolerance is 1e-3. A mutant that
// takes the joint velocity as the tip velocity gives a different torque and fails.
void CheckVelocityTermIsTipVelocity() {
	UnlimitedControl control;
	const ColumnVector<3, float> q = Joints(0.1f, 0.15f);
	ColumnVector<3, float> jointVelocity{};
	jointVelocity.elements[0] = 0.2f;

	const ColumnVector<3, float> reference = TipPosition(0.1, 0.15, 0.0);
	const ColumnVector<3, float> acceleration{};
	const ColumnVector<3, float> velocity{};

	double jacobian[2][2] = {};
	LinearJacobian(0.1, 0.15, jacobian);
	const double vx = jacobian[0][0] * 0.2;
	const double vy = jacobian[1][0] * 0.2;

	Planar arm;
	const ColumnVector<3, float> torque = control.Torque(arm, q, jointVelocity, reference, velocity, acceleration);

	double expected[2] = {};
	TorqueFromForce(0.1, 0.15, -40.0 * vx, -40.0 * vy, expected);
	CheckTorque(torque, expected, 1e-3);
}


// The saturation per axis. The reference is 1 m behind the tip along x, so K_d (p - p_d) = 400 N on x, clamped to the 30 N limit:
// F = (-30, 0, 0) with no velocity and no acceleration. The torque is J_v^T F.
void CheckSaturationPerAxis() {
	CartesianControl control;
	const ColumnVector<3, float> q = Joints(0.1f, 0.15f);
	const ColumnVector<3, float> jointVelocity{};
	const ColumnVector<3, float> acceleration{};
	const ColumnVector<3, float> velocity{};

	const ColumnVector<3, float> reference = TipPosition(0.1, 0.15, -1.0);

	Planar arm;
	const ColumnVector<3, float> torque = control.Torque(arm, q, jointVelocity, reference, velocity, acceleration);

	double expected[2] = {};
	TorqueFromForce(0.1, 0.15, -30.0, 0.0, expected);
	CheckTorque(torque, expected, 1e-3);
}


// The unlimited form takes no saturation: the same position error gives F = -400 N on x, and tau = J_v^T F. The torque is about 3600 N m
// per turn (400 N times the Jacobian's 9), and the float chain's relative rounding is about 1e-6, so its error is about 4e-3; the
// tolerance is 1e-2, not widened.
void CheckUnlimitedHasNoClamp() {
	UnlimitedControl control;
	const ColumnVector<3, float> q = Joints(0.1f, 0.15f);
	const ColumnVector<3, float> jointVelocity{};
	const ColumnVector<3, float> acceleration{};
	const ColumnVector<3, float> velocity{};

	const ColumnVector<3, float> reference = TipPosition(0.1, 0.15, -1.0);

	Planar arm;
	const ColumnVector<3, float> torque = control.Torque(arm, q, jointVelocity, reference, velocity, acceleration);

	double expected[2] = {};
	TorqueFromForce(0.1, 0.15, -400.0, 0.0, expected);
	CheckTorque(torque, expected, 1e-2);
}


// The stiffness refusal: a stiffness that is not positive is invalidParameter, and the stiffness is kept.
void CheckStiffnessRefused() {
	CartesianControl control;
	VHAL_CHECK(control.SetStiffness(0.0f) == ResultStatus::invalidParameter);
	VHAL_CHECK(control.SetStiffness(-1.0f) == ResultStatus::invalidParameter);
}


}


int main() {
	CheckZeroErrorIsMassTerm();
	CheckVelocityTermIsTipVelocity();
	CheckSaturationPerAxis();
	CheckUnlimitedHasNoClamp();
	CheckStiffnessRefused();

	return VhalCheck::Finish("TestImpedanceCartesian");
}
