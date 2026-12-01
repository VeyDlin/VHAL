#pragma once
#include <Utilities/Math/Geometry/Quaternion.h>
#include <Utilities/Math/Geometry/Rotation.h>
#include <Utilities/Math/Matrix/Cholesky.h>
#include <Utilities/Math/Matrix/Matrix.h>
#include <Utilities/Math/Trig.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <limits>
#include <numbers>


// The forward kinematics, the geometric Jacobian and the inverse kinematics of a serial arm from its Denavit-Hartenberg parameters, in
// the modified convention (Armstrong, Khatib and Burdick 1986, section 6 and Table A1, with the geometric definition of NASA Technical
// Paper 2585, 1986; Lynch and Park 2017, Modern Robotics, ch. 4 and 5, read for the Jacobian; ch. 6.2.2 for the inverse kinematics).
// The product of the modified transforms is derived from those definitions, not from the book by Craig (2005), which is not read.
//
// Row i of the table holds the parameters of joint i: the link length a and the link twist alpha of the link before the joint (a_{i-1}
// and alpha_{i-1} in the notation of Armstrong et al.), the offset d along the joint axis, and the offset theta about it. The transform of joint i at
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
// The inverse kinematics is the damped least squares step of the Newton-Raphson method (Lynch and Park 2017, ch. 6.2.2, eq. 6.6, the
// pseudoinverse; the damping of Wampler 1986 and Buss 2004). With the task error e (the position error in metres, and for the pose the
// orientation error SO3Log(R_target R_current^T) in turns) and the Jacobian J of the task rows, the step is
//
//   dq = J^T (J J^T + lambda^2 I)^-1 e.
//
// Its operator has singular values s / (s^2 + lambda^2), so |dq| <= |e| / (2 lambda) for every configuration. The matrix J J^T + lambda^2 I
// is factored by Cholesky; a factorisation that fails (lambda = 0 at a singular configuration) returns singular and leaves q unchanged.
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


// The Denavit-Hartenberg convention of the table: the modified (Craig) one, or the standard (distal) one, whose transform is
// Rz(theta) Tz(d) Tx(a) Rx(alpha) and whose joint axis is the z axis of the frame before the joint (Kuchenbecker 2012, MEAM 520
// Lecture 5, University of Pennsylvania, p. 15; Denavit and Hartenberg 1955).
enum class Convention {
	modified,
	standard
};


// The task of the inverse kinematics: the position of the tip (three rows), or its pose (position and orientation, six rows).
enum class Task {
	position,
	pose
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


// The damping of the solver when inverse kinematics is configured. Without the module the state is empty and takes no room.
template<bool enabled, std::floating_point T>
struct ArmDamping {
	constexpr explicit ArmDamping(T) {
	}
};


template<std::floating_point T>
struct ArmDamping<true, T> {
	T value{};

	constexpr explicit ArmDamping(T initial) : value(initial) {
	}
};


// The step limit of the solver when StepLimit is configured. Without the module the state is empty.
template<bool enabled, std::floating_point T>
struct ArmStep {
	constexpr explicit ArmStep(T) {
	}
};


template<std::floating_point T>
struct ArmStep<true, T> {
	T value{};

	constexpr explicit ArmStep(T initial) : value(initial) {
	}
};


// The lower and upper limits of every joint when JointLimits is configured, unbounded until SetJointLimits. Without the module the
// state is empty.
template<bool enabled, std::floating_point T, std::size_t N>
struct ArmLimits {
};


template<std::floating_point T, std::size_t N>
struct ArmLimits<true, T, N> {
	ColumnVector<N, T> lower{};
	ColumnVector<N, T> upper{};

	ArmLimits() {
		for (std::size_t index = 0; index < N; index++) {
			lower.elements[index] = std::numeric_limits<T>::lowest();
			upper.elements[index] = std::numeric_limits<T>::max();
		}
	}
};


// The configuration of an arm: the convention and the joint rows, in order from the base. Modified() is required, and one to six
// joints are added with Revolute and Prismatic. The optional modules are InverseKinematics(task, maximumIterations, damping),
// StepLimit(turns) (which needs InverseKinematics) and JointLimits(). The number type is float or double.
template<std::floating_point T>
class ArmBuilder {
public:
	using Real = T;
	static constexpr std::size_t capacity = 7;


private:
	bool hasModified = false;
	bool hasStandard = false;
	JointDescriptor<T> joints[capacity]{};
	std::size_t jointCountValue = 0;
	bool hasInverseKinematics = false;
	Task inverseTask = Task::position;
	std::size_t inverseIterations = 0;
	T inverseDamping{};
	bool hasStepLimit = false;
	T stepLimit{};
	bool hasJointLimits = false;


public:
	// The modified (Craig) convention: the transform of each row is Rx(alpha) Tx(a) Rz(theta) Tz(d).
	constexpr ArmBuilder& Modified() {
		hasModified = true;
		return *this;
	}


	// The standard (distal) convention: the transform of each row is Rz(theta) Tz(d) Tx(a) Rx(alpha), and the joint's axis is the z axis
	// of the frame before the joint. Modified() and Standard() are exclusive.
	constexpr ArmBuilder& Standard() {
		hasStandard = true;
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


	// The inverse kinematics on task, with at most maximumIterations steps in one Solve call and the initial damping lambda.
	constexpr ArmBuilder& InverseKinematics(Task task, std::size_t maximumIterations, T damping) {
		hasInverseKinematics = true;
		inverseTask = task;
		inverseIterations = maximumIterations;
		inverseDamping = damping;
		return *this;
	}


	// The largest change of any joint in one step of the solver, in turns (or metres for a prismatic joint). Needs InverseKinematics.
	constexpr ArmBuilder& StepLimit(T turns) {
		hasStepLimit = true;
		stepLimit = turns;
		return *this;
	}


	// The joint limits: SetJointLimits declares the bounds of each joint, and the solver clamps the joints to them.
	constexpr ArmBuilder& JointLimits() {
		hasJointLimits = true;
		return *this;
	}


	constexpr bool HasConvention() const {
		return hasModified || hasStandard;
	}


	constexpr bool HasBothConventions() const {
		return hasModified && hasStandard;
	}


	constexpr Convention ConventionValue() const {
		return hasStandard ? Convention::standard : Convention::modified;
	}


	// The number of joint rows added. A count above capacity is reported as it is, and the arm refuses it.
	constexpr std::size_t JointCount() const {
		return jointCountValue;
	}


	// The row of joint index, for index below JointCount() and below capacity.
	constexpr const JointDescriptor<T>& Joint(std::size_t index) const {
		return joints[index];
	}


	constexpr bool HasInverseKinematics() const {
		return hasInverseKinematics;
	}


	constexpr Task InverseTask() const {
		return inverseTask;
	}


	constexpr std::size_t InverseIterations() const {
		return inverseIterations;
	}


	constexpr T InverseDamping() const {
		return inverseDamping;
	}


	constexpr bool HasStepLimit() const {
		return hasStepLimit;
	}


	constexpr T StepLimitValue() const {
		return stepLimit;
	}


	constexpr bool HasJointLimits() const {
		return hasJointLimits;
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

	// The tolerance of the inverse kinematics: the norm of the position error in metres, and the norm of the orientation error in turns.
	static constexpr Real positionTolerance = Real(1e-5);
	static constexpr Real orientationTolerance = Real(1e-5);


private:
	static constexpr Config config = Make();

	static constexpr Convention convention = config.ConventionValue();
	static constexpr bool hasInverse = config.HasInverseKinematics();
	static constexpr bool hasStep = config.HasStepLimit();
	static constexpr bool hasLimits = config.HasJointLimits();
	static constexpr std::size_t taskRows = config.InverseTask() == Task::pose ? 6 : 3;

	static_assert(config.HasConvention(), "Arm: Convention is required");
	static_assert(!config.HasBothConventions(), "Arm: Modified and Standard are exclusive");
	static_assert(jointCount > 0, "Arm: at least one joint");
	static_assert(jointCount <= 6, "Arm: at most six joints");
	static_assert(!config.HasStepLimit() || config.HasInverseKinematics(), "Arm: StepLimit needs InverseKinematics");
	static_assert(!config.HasInverseKinematics() || config.InverseIterations() > 0, "Arm: InverseKinematics needs at least one iteration");
	static_assert(!config.HasInverseKinematics() || config.InverseDamping() >= Real(0), "Arm: InverseKinematics damping is negative");
	static_assert(!config.HasStepLimit() || config.StepLimitValue() > Real(0), "Arm: StepLimit is not positive");

	[[no_unique_address]] ArmDamping<hasInverse, Real> dampingState;
	[[no_unique_address]] ArmStep<hasStep, Real> stepState;
	[[no_unique_address]] ArmLimits<hasLimits, Real, jointCount> limitState;


public:
	Arm() : dampingState(config.InverseDamping()), stepState(config.StepLimitValue()) {
	}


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
			const Matrix<4, 4, Real> previous = frame;
			frame = frame * JointTransform(index, q.elements[index]);

			// The joint's axis and origin: the frame after the transform (modified), or the frame before it (standard).
			const Matrix<4, 4, Real>& axisFrame = convention == Convention::standard ? previous : frame;

			const JointDescriptor<Real>& joint = config.Joint(index);
			const Real zx = axisFrame(0, 2);
			const Real zy = axisFrame(1, 2);
			const Real zz = axisFrame(2, 2);
			const Real rx = tip(0, 3) - axisFrame(0, 3);
			const Real ry = tip(1, 3) - axisFrame(1, 3);
			const Real rz = tip(2, 3) - axisFrame(2, 3);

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


	// Sets the damping lambda of the solver. A negative value is refused and the old one kept. Declared only with InverseKinematics.
	ResultStatus SetDamping(Real lambda) requires (hasInverse) {
		if (!(lambda >= Real(0))) {
			return ResultStatus::invalidParameter;
		}

		dampingState.value = lambda;
		return ResultStatus::ok;
	}


	// Sets the step limit in turns (metres for a prismatic joint). A value that is not positive is refused. Declared only with StepLimit.
	ResultStatus SetStepLimit(Real turns) requires (hasStep) {
		if (!(turns > Real(0))) {
			return ResultStatus::invalidParameter;
		}

		stepState.value = turns;
		return ResultStatus::ok;
	}


	// Sets the lower and upper limit of joint index. An index out of range is outOfRange; a lower limit above the upper one is refused
	// and the old limits are kept. Declared only with JointLimits.
	ResultStatus SetJointLimits(std::size_t index, Real lower, Real upper) requires (hasLimits) {
		if (index >= jointCount) {
			return ResultStatus::outOfRange;
		}

		if (!(lower <= upper)) {
			return ResultStatus::invalidParameter;
		}

		limitState.lower.elements[index] = lower;
		limitState.upper.elements[index] = upper;
		return ResultStatus::ok;
	}


	// One call of the solver. It takes at most steps steps (steps above the builder's maximum is outOfRange, and q is not changed). With
	// JointLimits, q is clamped to the limits first, so the answer is inside them whatever the start. The status is ok when the error at
	// q is within the tolerance (q is then the answer), inProgress when the steps are used up, and singular when a step cannot be taken
	// (q keeps the clamped value). Declared only with InverseKinematics.
	ResultStatus Solve(const Matrix<4, 4, Real>& target, ColumnVector<jointCount, Real>& q, std::size_t steps) requires (hasInverse) {
		if (steps > config.InverseIterations()) {
			return ResultStatus::outOfRange;
		}

		if constexpr (hasLimits) {
			ClampToLimits(q);
		}

		for (std::size_t iteration = 0; ; iteration++) {
			const ColumnVector<taskRows, Real> error = TaskError(target, Forward(q));
			if (Converged(error)) {
				return ResultStatus::ok;
			}

			if (iteration == steps) {
				return ResultStatus::inProgress;
			}

			const ResultStatus status = Step(error, q);
			if (status != ResultStatus::ok) {
				return status;
			}
		}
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
		if constexpr (convention == Convention::standard) {
			// Rz(theta) Tz(d) Tx(a) Rx(alpha): the rotation Rz(theta) Rx(alpha), the origin Rz(theta) (a, 0, d).
			transform(0, 0) = cosTheta;
			transform(0, 1) = -sinTheta * cosAlpha;
			transform(0, 2) = sinTheta * sinAlpha;
			transform(0, 3) = joint.a * cosTheta;
			transform(1, 0) = sinTheta;
			transform(1, 1) = cosTheta * cosAlpha;
			transform(1, 2) = -cosTheta * sinAlpha;
			transform(1, 3) = joint.a * sinTheta;
			transform(2, 0) = Real(0);
			transform(2, 1) = sinAlpha;
			transform(2, 2) = cosAlpha;
			transform(2, 3) = d;
		} else {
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
		}

		transform(3, 0) = Real(0);
		transform(3, 1) = Real(0);
		transform(3, 2) = Real(0);
		transform(3, 3) = Real(1);
		return transform;
	}


	// The task error from the target and the reached pose: the position error in metres (rows 0 to 2), and for the pose the orientation
	// error in turns (rows 3 to 5), the rotation vector of R_target R_current^T.
	ColumnVector<taskRows, Real> TaskError(const Matrix<4, 4, Real>& target, const Matrix<4, 4, Real>& reached) const {
		ColumnVector<taskRows, Real> error{};
		for (std::size_t row = 0; row < 3; row++) {
			error.elements[row] = target(row, 3) - reached(row, 3);
		}

		if constexpr (taskRows == 6) {
			Matrix<3, 3, Real> goal{};
			Matrix<3, 3, Real> current{};
			for (std::size_t row = 0; row < 3; row++) {
				for (std::size_t column = 0; column < 3; column++) {
					goal(row, column) = target(row, column);
					current(row, column) = reached(row, column);
				}
			}

			const Quaternion<Real> difference = FromRotationMatrix(goal) * FromRotationMatrix(current).Conjugate();
			const ColumnVector<3, Real> rotation = SO3Log(difference);
			const Real turn = Real(2) * std::numbers::pi_v<Real>;
			for (std::size_t row = 0; row < 3; row++) {
				error.elements[3 + row] = rotation.elements[row] / turn;
			}
		}

		return error;
	}


	// True when the position error, and for the pose the orientation error, have norms within the tolerances.
	bool Converged(const ColumnVector<taskRows, Real>& error) const {
		Real positionSquared = Real(0);
		for (std::size_t row = 0; row < 3; row++) {
			positionSquared += error.elements[row] * error.elements[row];
		}

		if (positionSquared > positionTolerance * positionTolerance) {
			return false;
		}

		if constexpr (taskRows == 6) {
			Real orientationSquared = Real(0);
			for (std::size_t row = 3; row < 6; row++) {
				orientationSquared += error.elements[row] * error.elements[row];
			}

			if (orientationSquared > orientationTolerance * orientationTolerance) {
				return false;
			}
		}

		return true;
	}


	// One damped least squares step: dq = J^T (J J^T + lambda^2 I)^-1 e on the task rows, scaled to the step limit, added to q and clamped to
	// the joint limits. q is not changed when the factorisation fails (singular).
	ResultStatus Step(const ColumnVector<taskRows, Real>& error, ColumnVector<jointCount, Real>& q) {
		const Matrix<6, jointCount, Real> jacobian = Jacobian(q);
		Matrix<taskRows, jointCount, Real> rows{};
		for (std::size_t row = 0; row < taskRows; row++) {
			for (std::size_t column = 0; column < jointCount; column++) {
				rows(row, column) = jacobian(row, column);
			}
		}

		const Real lambda = dampingState.value;
		Matrix<taskRows, taskRows, Real> gram = rows * rows.Transposed();
		for (std::size_t index = 0; index < taskRows; index++) {
			gram(index, index) += lambda * lambda;
		}

		const Result<CholeskyDecomposition<taskRows, Real>, ResultStatus> factor = CholeskyDecomposition<taskRows, Real>::Factor(gram);
		if (factor.IsErr()) {
			return ResultStatus::singular;
		}

		const ColumnVector<taskRows, Real> weighted = factor.Value().Solve(error);
		ColumnVector<jointCount, Real> change = rows.Transposed() * weighted;

		if constexpr (hasStep) {
			Real largest = Real(0);
			for (std::size_t joint = 0; joint < jointCount; joint++) {
				const Real magnitude = std::abs(change.elements[joint]);
				if (magnitude > largest) {
					largest = magnitude;
				}
			}

			if (largest > stepState.value) {
				const Real scale = stepState.value / largest;
				for (std::size_t joint = 0; joint < jointCount; joint++) {
					change.elements[joint] *= scale;
				}
			}
		}

		for (std::size_t joint = 0; joint < jointCount; joint++) {
			q.elements[joint] += change.elements[joint];
		}

		if constexpr (hasLimits) {
			ClampToLimits(q);
		}

		return ResultStatus::ok;
	}


	// Clamps every joint of q to its limits. Declared only with JointLimits.
	void ClampToLimits(ColumnVector<jointCount, Real>& q) const requires (hasLimits) {
		for (std::size_t joint = 0; joint < jointCount; joint++) {
			if (q.elements[joint] < limitState.lower.elements[joint]) {
				q.elements[joint] = limitState.lower.elements[joint];
			}

			if (q.elements[joint] > limitState.upper.elements[joint]) {
				q.elements[joint] = limitState.upper.elements[joint];
			}
		}
	}
};


}
