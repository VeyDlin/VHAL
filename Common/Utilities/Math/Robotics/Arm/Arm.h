#pragma once
#include <Utilities/Math/Matrix/Matrix.h>
#include <Utilities/Math/Trig.h>
#include <concepts>
#include <cstddef>
#include <numbers>


// The forward kinematics and the geometric Jacobian of a serial arm from its Denavit-Hartenberg parameters, in the modified (Craig)
// convention (Craig 2005, Introduction to Robotics, ch. 3; Lynch and Park 2017, Modern Robotics, ch. 4 and 5, read for the Jacobian).
//
// Row i of the table holds the parameters of joint i: the link length a and the link twist alpha of the link before the joint (a_{i-1}
// and alpha_{i-1} in Craig's notation), the offset d along the joint axis, and the offset theta about it. The transform of joint i at
// its variable q is
//
//   T_i = Rx(alpha) Tx(a) Rz(theta + q) Tz(d)        revolute: theta is the offset, the variable turns the joint;
//   T_i = Rx(alpha) Tx(a) Rz(theta) Tz(d + q)        prismatic: d is the offset, the variable slides the joint.
//
// The forward kinematics is the product T_1 T_2 ... T_N (the pose of the last frame in the base frame). Units: lengths in metres;
// the angles alpha, theta and the revolute variables in turns (W4), so one turn is 2 pi radians. A prismatic variable is in metres.
//
// The Jacobian is the derivative of the tip's pose with respect to the joint variables, in the base frame. Let z_i be the axis of
// joint i (the z axis of frame i, the frame after the transform of joint i) and p_i its origin, and p_e the origin of the last frame.
// The column of a revolute joint is (2 pi z_i x (p_e - p_i), z_i): the linear rows are in metres per turn, the angular rows are the
// axis in turns per turn. The column of a prismatic joint is (z_i, 0). The linear rows carry the factor 2 pi, since a turn of the joint
// is 2 pi radians of rotation about z_i and the speed of the tip is that rotation times the lever arm.
//
// The number type is float or double (the brief restricts the track to these two types). The matrices are the wave-1 Matrix.
//
// Usage: the builder is the configuration, and the class is selected by the builder (Make returns the builder).
//
//   using Planar = Robotics::Arm<+[] {
//       return Robotics::ArmBuilder<float>().Modified().Revolute(0.0f, 0.0f, 0.0f, 0.0f).Revolute(1.0f, 0.0f, 0.0f, 0.0f);
//   }>;


namespace Robotics {


// The kind of a joint: a revolute joint turns about its axis, a prismatic joint slides along it.
enum class JointKind {
	revolute,
	prismatic
};


// The Denavit-Hartenberg convention of the table. Only the modified convention is built (the standard one waits for its source).
enum class Convention {
	modified,
	standard
};


// The parameters of one joint row: the kind, then a and alpha (metres and turns), the offset d (metres) and the offset theta (turns).
template<std::floating_point T>
struct JointDescriptor {
	JointKind kind{};
	T a{};
	T alpha{};
	T d{};
	T theta{};
};


// The configuration of an arm: the convention and the joint rows, in order from the base. Modified() is required, and one to six
// joints are added with Revolute and Prismatic. The number type is float or double.
template<std::floating_point T>
class ArmBuilder {
public:
	using Real = T;
	static constexpr std::size_t capacity = 7;


private:
	Convention conventionValue = Convention::modified;
	bool hasConvention = false;
	JointDescriptor<T> joints[capacity]{};
	std::size_t jointCountValue = 0;


public:
	// The modified (Craig) convention: the transform of each row is Rx(alpha) Tx(a) Rz(theta) Tz(d).
	constexpr ArmBuilder& Modified() {
		conventionValue = Convention::modified;
		hasConvention = true;
		return *this;
	}


	// A revolute joint row. The arguments are a and alpha (metres and turns), the offset d (metres) and the offset theta (turns).
	constexpr ArmBuilder& Revolute(T a, T alpha, T d, T theta) {
		AddJoint(JointKind::revolute, a, alpha, d, theta);
		return *this;
	}


	// A prismatic joint row. The arguments are the same as for Revolute; the variable is added to d.
	constexpr ArmBuilder& Prismatic(T a, T alpha, T d, T theta) {
		AddJoint(JointKind::prismatic, a, alpha, d, theta);
		return *this;
	}


	constexpr bool HasConvention() const {
		return hasConvention;
	}


	constexpr Convention ConventionValue() const {
		return conventionValue;
	}


	// The number of joint rows added. A count above capacity is reported as it is, and the arm refuses it.
	constexpr std::size_t JointCount() const {
		return jointCountValue;
	}


	// The row of joint index, for index below JointCount() and below capacity.
	constexpr const JointDescriptor<T>& Joint(std::size_t index) const {
		return joints[index];
	}


private:
	constexpr void AddJoint(JointKind kind, T a, T alpha, T d, T theta) {
		if (jointCountValue < capacity) {
			joints[jointCountValue].kind = kind;
			joints[jointCountValue].a = a;
			joints[jointCountValue].alpha = alpha;
			joints[jointCountValue].d = d;
			joints[jointCountValue].theta = theta;
		}

		jointCountValue++;
	}
};


// The arm of a configuration. The joint count is a template size, so the joint variables and the Jacobian are sized at compile time.
template<auto Make>
class Arm {
public:
	using Config = decltype(Make());
	using Real = typename Config::Real;
	static constexpr std::size_t jointCount = Make().JointCount();


private:
	static constexpr Config config = Make();

	static_assert(config.HasConvention(), "Arm: Convention is required");
	static_assert(jointCount > 0, "Arm: at least one joint");
	static_assert(jointCount <= 6, "Arm: at most six joints");


public:
	// The pose of the last frame in the base frame, as a 4 by 4 homogeneous matrix. q holds one variable per joint: a turn for a
	// revolute joint, a length in metres for a prismatic one.
	Matrix<4, 4, Real> Forward(const ColumnVector<jointCount, Real>& q) const {
		Matrix<4, 4, Real> pose = Matrix<4, 4, Real>::Identity();
		for (std::size_t index = 0; index < jointCount; index++) {
			pose = pose * JointTransform(index, q.elements[index]);
		}

		return pose;
	}


	// The geometric Jacobian at q, 6 by jointCount: the rows 0 to 2 are the linear velocity of the tip in metres per turn (or per
	// metre), the rows 3 to 5 the angular velocity in turns per turn (or per metre). See the header comment for the columns.
	Matrix<6, jointCount, Real> Jacobian(const ColumnVector<jointCount, Real>& q) const {
		const Matrix<4, 4, Real> tip = Forward(q);
		Matrix<6, jointCount, Real> jacobian{};
		Matrix<4, 4, Real> frame = Matrix<4, 4, Real>::Identity();
		for (std::size_t index = 0; index < jointCount; index++) {
			frame = frame * JointTransform(index, q.elements[index]);

			const JointDescriptor<Real>& joint = config.Joint(index);
			const Real zx = frame(0, 2);
			const Real zy = frame(1, 2);
			const Real zz = frame(2, 2);
			const Real rx = tip(0, 3) - frame(0, 3);
			const Real ry = tip(1, 3) - frame(1, 3);
			const Real rz = tip(2, 3) - frame(2, 3);

			if (joint.kind == JointKind::revolute) {
				const Real turn = Real(2) * std::numbers::pi_v<Real>;
				jacobian(0, index) = turn * (zy * rz - zz * ry);
				jacobian(1, index) = turn * (zz * rx - zx * rz);
				jacobian(2, index) = turn * (zx * ry - zy * rx);
				jacobian(3, index) = zx;
				jacobian(4, index) = zy;
				jacobian(5, index) = zz;
			} else {
				jacobian(0, index) = zx;
				jacobian(1, index) = zy;
				jacobian(2, index) = zz;
				jacobian(3, index) = Real(0);
				jacobian(4, index) = Real(0);
				jacobian(5, index) = Real(0);
			}
		}

		return jacobian;
	}


private:
	// The transform of joint index at its variable, in the modified convention: Rx(alpha) Tx(a) Rz(theta) Tz(d), with the variable
	// added to theta (revolute) or to d (prismatic). The angles are turns, converted here to radians.
	Matrix<4, 4, Real> JointTransform(std::size_t index, Real value) const {
		const JointDescriptor<Real>& joint = config.Joint(index);
		const Real turn = Real(2) * std::numbers::pi_v<Real>;
		const bool revolute = joint.kind == JointKind::revolute;
		const Real theta = revolute ? turn * (joint.theta + value) : turn * joint.theta;
		const Real d = revolute ? joint.d : joint.d + value;
		const Real alpha = turn * joint.alpha;

		const Real sinTheta = Sin(theta);
		const Real cosTheta = Cos(theta);
		const Real sinAlpha = Sin(alpha);
		const Real cosAlpha = Cos(alpha);

		Matrix<4, 4, Real> transform{};
		transform(0, 0) = cosTheta;
		transform(0, 1) = -sinTheta;
		transform(0, 2) = Real(0);
		transform(0, 3) = joint.a;
		transform(1, 0) = cosAlpha * sinTheta;
		transform(1, 1) = cosAlpha * cosTheta;
		transform(1, 2) = -sinAlpha;
		transform(1, 3) = -sinAlpha * d;
		transform(2, 0) = sinAlpha * sinTheta;
		transform(2, 1) = sinAlpha * cosTheta;
		transform(2, 2) = cosAlpha;
		transform(2, 3) = cosAlpha * d;
		transform(3, 0) = Real(0);
		transform(3, 1) = Real(0);
		transform(3, 2) = Real(0);
		transform(3, 3) = Real(1);
		return transform;
	}
};


}
