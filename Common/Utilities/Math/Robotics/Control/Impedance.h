#pragma once
#include <Utilities/Math/ConstexprMath.h>
#include <Utilities/Math/Matrix/Matrix.h>
#include <Utilities/Result/ResultStatus.h>
#include <concepts>
#include <cstddef>
#include <type_traits>


// One-axis impedance control (force out) and admittance control (position out), after Lynch and Park (2017, Modern Robotics, preprint of
// May 2017, section 11.7, pp. 443 to 445). The target behaviour is eq. 11.64, M x'' + B x' + K x = f_ext, with the references x_d for the
// displacement: M (x'' - x_d'') + B (x' - x_d') + K (x - x_d) = f_ext.
//
// Impedance. The actuator force of a mass m, m x'' = u + f_ext, that realises the target is, from eq. 11.65 with the references and the
// arm model m:
//   without shaping (the default): u = M_d x_d'' - B_d (x' - x_d') - K_d (x - x_d), the compensation term of eq. 11.65 dropped (p. 444);
//   with InertiaShaping(m):        u = (m - M_d) x'' + M_d x_d'' - B_d (x' - x_d') - K_d (x - x_d), with the measured acceleration x''.
// The shaped law is exact for any m. The unshaped law is exact when m = M_d, and its residual is (m - M_d) x''.
//
// Admittance. The output is the reference x_d of an inner position loop, for the force f_ext of a sensor. The system is
// M x'' + B x' + K x = f_ext, and the update is the exact zero-order hold of that system for a force held over each sample of length
// period (the derivation and the steps are on the wiki page). The coefficients are computed at compile time for the builder's
// constants, and at run time, in the same closed form, when SetStiffness changes the stiffness.
//
// Units are SI: metres, seconds and newtons. The number type is float or double (the brief restricts the track to these two types).
//
// Usage: the builder is the configuration, and the class is selected by the builder (Make returns the builder).
//
//   using Compliance = Robotics::Impedance<+[] {
//       return Robotics::ImpedanceBuilder<float>().Impedance().Axis().Mass(2.0f).Damping(40.0f).Stiffness(400.0f).Saturation(30.0f);
//   }>;


namespace Robotics {


namespace ImpedanceDetail {


// The coefficients of the exact update over one sample. The position and velocity of the reference after the sample are
//   x' = positionFromPosition * x + positionFromVelocity * v + positionFromForce * f,
//   v' = velocityFromPosition * x + velocityFromVelocity * v + velocityFromForce * f.
template<std::floating_point T>
struct AdmittanceStep {
	T positionFromPosition{};
	T positionFromVelocity{};
	T positionFromForce{};
	T velocityFromPosition{};
	T velocityFromVelocity{};
	T velocityFromForce{};
};


// e^(-decayExponent) times sin(z) / z and times cos(z) for z^2 = u, given as the two functions of u that the update needs: for u > 0
// they are the trigonometric functions of sqrt(u), for u < 0 the hyperbolic functions of sqrt(-u). The decay is folded in here, so no
// intermediate is larger than one. For u < 0 the growing exponential is e^(z - decayExponent) with z = sqrt(-u) below decayExponent (as
// K / M > 0), so the exponent is never above zero and the result stays finite for any sample product. Within |u| <= 1 the series are
// summed (twelve terms reach below the rounding of the type); outside it the closed forms are used, which have no cancellation at |u| >= 1.
template<std::floating_point T>
constexpr void OscillationTerms(T u, T decayExponent, T& ratio, T& cosine) {
	if (u <= T(1) && u >= T(-1)) {
		const T x = -u;
		T sineTerm = T(1);
		T cosineTerm = T(1);
		T sineSum = T(1);
		T cosineSum = T(1);

		for (int n = 1; n <= 12; ++n) {
			sineTerm = sineTerm * x / static_cast<T>((2 * n) * (2 * n + 1));
			cosineTerm = cosineTerm * x / static_cast<T>((2 * n - 1) * (2 * n));
			sineSum += sineTerm;
			cosineSum += cosineTerm;
		}

		const T decay = ConstexprMath::Exponential(-decayExponent);
		ratio = decay * sineSum;
		cosine = decay * cosineSum;
		return;
	}

	if (u > T(1)) {
		const T z = ConstexprMath::SquareRoot(u);
		const T decay = ConstexprMath::Exponential(-decayExponent);
		ratio = decay * ConstexprMath::Sine(z) / z;
		cosine = decay * ConstexprMath::Cosine(z);
		return;
	}

	const T z = ConstexprMath::SquareRoot(-u);
	const T up = ConstexprMath::Exponential(z - decayExponent);
	const T down = ConstexprMath::Exponential(-z - decayExponent);
	ratio = (up - down) / (T(2) * z);
	cosine = (up + down) / T(2);
}


// The exact update of M x'' + B x' + K x = f over one sample of length h, with the force held over the sample. The homogeneous solution
// with y(0) = 0 and y'(0) = 1 is y(t) = e^(-sigma t) h(t) with sigma = B / (2M), and its value and slope at h are
//   a = y(h) = e^(-sigma h) h S(u),  b = y'(h) = e^(-sigma h) (C(u) - sigma h S(u)),
// where u = h^2 (K/M - sigma^2) and S, C are OscillationTerms. The solution with x(0) = x0 and x'(0) = v0 under the constant force f has
// x(h) = f/K + (x0 - f/K)(b + p a) + v0 a and v(h) = -q a (x0 - f/K) + b v0, with p = B/M and q = K/M. The coefficients follow from it.
template<std::floating_point T>
constexpr AdmittanceStep<T> MakeAdmittanceStep(T mass, T damping, T stiffness, T period) {
	const T p = damping / mass;
	const T q = stiffness / mass;
	const T sigma = p / T(2);
	const T u = period * period * (q - p * p / T(4));

	T ratio{};
	T cosine{};
	OscillationTerms(u, sigma * period, ratio, cosine);

	const T a = period * ratio;
	const T b = cosine - sigma * period * ratio;
	const T positionFromPosition = b + p * a;

	AdmittanceStep<T> step{};
	step.positionFromPosition = positionFromPosition;
	step.positionFromVelocity = a;
	step.positionFromForce = (T(1) - positionFromPosition) / stiffness;
	step.velocityFromPosition = -q * a;
	step.velocityFromVelocity = b;
	step.velocityFromForce = q * a / stiffness;
	return step;
}


}


// The configuration of the one-axis impedance or admittance. The number type is float or double. Impedance() or Admittance() is
// required and exclusive; Axis is required; Mass, Damping and Stiffness are required. Saturation needs Impedance. InertiaShaping needs
// Impedance and takes the plant's mass m. Period is required for Admittance and refused for Impedance.
template<std::floating_point T>
class ImpedanceBuilder {
public:
	using Real = T;


private:
	bool impedanceMode = false;
	bool admittanceMode = false;
	bool hasAxis = false;
	T massValue{};
	bool hasMass = false;
	T dampingValue{};
	bool hasDamping = false;
	T stiffnessValue{};
	bool hasStiffness = false;
	T saturationValue{};
	bool hasSaturation = false;
	T plantMassValue{};
	bool hasShaping = false;
	T periodValue{};
	bool hasPeriod = false;
	bool hasCartesian = false;
	std::size_t cartesianJointCount = 0;


public:
	// The impedance law: force out.
	constexpr ImpedanceBuilder& Impedance() {
		impedanceMode = true;
		return *this;
	}


	// The admittance: position out, from the measured force.
	constexpr ImpedanceBuilder& Admittance() {
		admittanceMode = true;
		return *this;
	}


	// One axis: a position on a line.
	constexpr ImpedanceBuilder& Axis() {
		hasAxis = true;
		return *this;
	}


	// Cartesian space: the position of the tip of the arm ArmType (its joint count is taken from it), with the same law on each of the
	// three axes and the joint torques through the arm's linear Jacobian. The arm is given to Torque, not stored.
	template<typename ArmType>
	constexpr ImpedanceBuilder& Cartesian() {
		hasCartesian = true;
		cartesianJointCount = ArmType::jointCount;
		return *this;
	}


	// The desired virtual mass M_d, in kg. It is positive.
	constexpr ImpedanceBuilder& Mass(T value) {
		massValue = value;
		hasMass = true;
		return *this;
	}


	// The desired damping B_d, in N s/m. It is not negative.
	constexpr ImpedanceBuilder& Damping(T value) {
		dampingValue = value;
		hasDamping = true;
		return *this;
	}


	// The desired stiffness K_d, in N/m. It is positive. It can be set at run time.
	constexpr ImpedanceBuilder& Stiffness(T value) {
		stiffnessValue = value;
		hasStiffness = true;
		return *this;
	}


	// The force limit of the impedance output, in N (the output is clamped to plus and minus this value). It is positive.
	constexpr ImpedanceBuilder& Saturation(T value) {
		saturationValue = value;
		hasSaturation = true;
		return *this;
	}


	// The inertia shaping with the plant's mass m, in kg: the law takes the measured acceleration (ForceShaped).
	constexpr ImpedanceBuilder& InertiaShaping(T plantMass) {
		plantMassValue = plantMass;
		hasShaping = true;
		return *this;
	}


	// The sample period of the admittance, in seconds. It is positive.
	constexpr ImpedanceBuilder& Period(T seconds) {
		periodValue = seconds;
		hasPeriod = true;
		return *this;
	}


	constexpr bool HasMode() const {
		return impedanceMode != admittanceMode;
	}


	constexpr bool HasBothModes() const {
		return impedanceMode && admittanceMode;
	}


	constexpr bool IsImpedance() const {
		return impedanceMode;
	}


	constexpr bool IsAdmittance() const {
		return admittanceMode;
	}


	constexpr bool HasAxis() const {
		return hasAxis;
	}


	constexpr bool HasCartesian() const {
		return hasCartesian;
	}


	constexpr std::size_t CartesianJoints() const {
		return cartesianJointCount;
	}


	constexpr bool HasMass() const {
		return hasMass;
	}


	constexpr T MassValue() const {
		return massValue;
	}


	constexpr bool HasDamping() const {
		return hasDamping;
	}


	constexpr T DampingValue() const {
		return dampingValue;
	}


	constexpr bool HasStiffness() const {
		return hasStiffness;
	}


	constexpr T StiffnessValue() const {
		return stiffnessValue;
	}


	constexpr bool HasSaturation() const {
		return hasSaturation;
	}


	constexpr T SaturationValue() const {
		return saturationValue;
	}


	constexpr bool HasShaping() const {
		return hasShaping;
	}


	constexpr T PlantMassValue() const {
		return plantMassValue;
	}


	constexpr bool HasPeriod() const {
		return hasPeriod;
	}


	constexpr T PeriodValue() const {
		return periodValue;
	}
};


namespace ImpedanceDetail {


// The saturation limit, held only when the configuration has a Saturation.
template<std::floating_point T, bool enabled>
struct SaturationOf {
	constexpr explicit SaturationOf(T) {
	}
};


template<std::floating_point T>
struct SaturationOf<T, true> {
	T limit{};

	constexpr explicit SaturationOf(T value) :
		limit(value) {
	}
};


// The admittance's step, position and velocity, held only for an Admittance configuration.
template<std::floating_point T, bool enabled>
struct AdmittanceStateOf {
	constexpr explicit AdmittanceStateOf(AdmittanceStep<T>) {
	}
};


template<std::floating_point T>
struct AdmittanceStateOf<T, true> {
	AdmittanceStep<T> step{};
	T position{};
	T velocity{};

	constexpr explicit AdmittanceStateOf(AdmittanceStep<T> initial) :
		step(initial) {
	}
};


}


// The impedance or admittance of a configuration. Force is the impedance law (one axis, optional saturation and shaping); Step is the
// admittance update (one sample). The class is selected by the builder, and a block that is not configured has no code.
template<auto Make>
class Impedance {
public:
	using Config = decltype(Make());
	using Real = typename Config::Real;


private:
	static constexpr Config config = Make();

	static_assert(config.HasMode(), "Impedance: Impedance() or Admittance() is required");
	static_assert(!config.HasBothModes(), "Impedance: Impedance() and Admittance() are exclusive");
	static_assert(config.HasAxis() || config.HasCartesian(), "Impedance: Axis or Cartesian is required");
	static_assert(!config.HasAxis() || !config.HasCartesian(), "Impedance: Axis and Cartesian are exclusive");
	static_assert(!config.IsAdmittance() || !config.HasCartesian(), "Impedance: Cartesian admittance is not in this version");
	static_assert(!config.HasCartesian() || !config.HasShaping(), "Impedance: InertiaShaping in Cartesian space is not in this version");
	static_assert(config.HasMass(), "Impedance: Mass is required");
	static_assert(config.HasDamping(), "Impedance: Damping is required");
	static_assert(config.HasStiffness(), "Impedance: Stiffness is required");
	static_assert(config.MassValue() > Real(0), "Impedance: the mass must be positive");
	static_assert(config.DampingValue() >= Real(0), "Impedance: the damping must not be negative");
	static_assert(config.StiffnessValue() > Real(0), "Impedance: the stiffness must be positive");
	static_assert(!config.HasSaturation() || config.SaturationValue() > Real(0), "Impedance: the saturation limit must be positive");
	static_assert(!config.HasShaping() || config.PlantMassValue() > Real(0), "Impedance: the plant mass must be positive");
	static_assert(!config.HasPeriod() || config.PeriodValue() > Real(0), "Impedance: the period must be positive");
	static_assert(!config.IsAdmittance() || config.HasPeriod(), "Impedance: Period is required for Admittance");
	static_assert(!config.IsImpedance() || !config.HasPeriod(), "Impedance: Period is for Admittance");
	static_assert(!config.IsAdmittance() || !config.HasSaturation(), "Impedance: Saturation needs Impedance");
	static_assert(!config.IsAdmittance() || !config.HasShaping(), "Impedance: InertiaShaping needs Impedance");

	static constexpr bool admittance = config.IsAdmittance();
	static constexpr bool saturated = config.HasSaturation();
	static constexpr bool shaped = config.HasShaping();
	static constexpr bool cartesian = config.HasCartesian();
	static constexpr std::size_t cartesianJoints = config.CartesianJoints();
	static constexpr Real desiredMass = config.MassValue();
	static constexpr Real desiredDamping = config.DampingValue();
	static constexpr Real plantMass = config.PlantMassValue();
	static constexpr Real saturationLimit = config.SaturationValue();
	static constexpr Real period = config.PeriodValue();
	static constexpr Real initialStiffness = config.StiffnessValue();
	static constexpr ImpedanceDetail::AdmittanceStep<Real> initialStep =
		ImpedanceDetail::MakeAdmittanceStep<Real>(desiredMass, desiredDamping, initialStiffness, period);

	Real stiffness = initialStiffness;
	[[no_unique_address]] ImpedanceDetail::SaturationOf<Real, saturated> saturation{saturationLimit};
	[[no_unique_address]] ImpedanceDetail::AdmittanceStateOf<Real, admittance> admittanceState{initialStep};


public:
	// Sets the stiffness K (N/m). A value that is not positive is refused and the previous stiffness is kept. For an admittance the
	// coefficients are recomputed in the closed form of the update.
	ResultStatus SetStiffness(Real value) {
		if (!(value > Real(0))) {
			return ResultStatus::invalidParameter;
		}

		stiffness = value;
		if constexpr (admittance) {
			admittanceState.step = ImpedanceDetail::MakeAdmittanceStep<Real>(desiredMass, desiredDamping, stiffness, period);
		}
		return ResultStatus::ok;
	}


	// Sets the force limit (N). A value that is not positive is refused and the previous limit is kept.
	ResultStatus SetSaturation(Real value) requires (saturated) {
		if (!(value > Real(0))) {
			return ResultStatus::invalidParameter;
		}

		saturation.limit = value;
		return ResultStatus::ok;
	}


	// The impedance law: the force the actuator applies, from the references of position, velocity and acceleration and from the
	// measured position and velocity. Without shaping, the measured acceleration is not used.
	Real Force(Real referencePosition, Real referenceVelocity, Real referenceAcceleration, Real position, Real velocity) const {
		static_assert(!admittance, "Impedance: Force is the impedance law; an Admittance has Step");
		static_assert(!shaped, "Impedance: with InertiaShaping the law takes the measured acceleration: call ForceShaped");
		static_assert(!cartesian, "Impedance: Force is the axis law; a Cartesian impedance has Torque");

		return Limit(desiredMass * referenceAcceleration - desiredDamping * (velocity - referenceVelocity) - stiffness * (position - referencePosition));
	}


	// The impedance law with the inertia shaping: the same terms plus (m - M_d) times the measured acceleration.
	Real ForceShaped(Real referencePosition, Real referenceVelocity, Real referenceAcceleration, Real position, Real velocity,
		Real measuredAcceleration) const {
		static_assert(!admittance, "Impedance: ForceShaped is the impedance law; an Admittance has Step");
		static_assert(shaped, "Impedance: ForceShaped needs InertiaShaping");

		return Limit((plantMass - desiredMass) * measuredAcceleration + desiredMass * referenceAcceleration
			- desiredDamping * (velocity - referenceVelocity) - stiffness * (position - referencePosition));
	}


	// The admittance: one sample with the external force held over it. The result is the reference position after the sample.
	Real Step(Real externalForce) {
		static_assert(admittance, "Impedance: Step is the admittance; an Impedance has Force");

		const ImpedanceDetail::AdmittanceStep<Real>& coefficients = admittanceState.step;
		const Real nextPosition = coefficients.positionFromPosition * admittanceState.position
			+ coefficients.positionFromVelocity * admittanceState.velocity + coefficients.positionFromForce * externalForce;
		const Real nextVelocity = coefficients.velocityFromPosition * admittanceState.position
			+ coefficients.velocityFromVelocity * admittanceState.velocity + coefficients.velocityFromForce * externalForce;

		admittanceState.position = nextPosition;
		admittanceState.velocity = nextVelocity;
		return admittanceState.position;
	}


	// Restarts the admittance from rest at the origin of its reference.
	void Reset() {
		static_assert(admittance, "Impedance: Reset is the admittance's; an Impedance has no state");

		admittanceState.position = Real(0);
		admittanceState.velocity = Real(0);
	}


	// The Cartesian impedance law: the force on each axis of the tip, F_k = M_d a_k - B_d (v_k - v_d,k) - K_d (p_k - p_d,k), limited per
	// axis, and the joint torques tau = J_v^T F. The tip position p is the arm's forward kinematics at q, its velocity v the linear rows
	// of the Jacobian times the joint velocity. Units: metres, metres per second, turns per second for the joint velocity, and the torque in
	// newton metres per turn (the conjugate of a turn-valued joint variable). The arm is passed in (its joint count is checked).
	template<typename ArmType>
	ColumnVector<cartesianJoints, Real> Torque(const ArmType& arm,
		const ColumnVector<cartesianJoints, Real>& q,
		const ColumnVector<cartesianJoints, Real>& jointVelocity,
		const ColumnVector<3, Real>& referencePosition,
		const ColumnVector<3, Real>& referenceVelocity,
		const ColumnVector<3, Real>& referenceAcceleration) const requires (cartesian) {
		static_assert(ArmType::jointCount == cartesianJoints, "Impedance: the arm's joint count differs from Cartesian<Arm>()");

		const Matrix<4, 4, Real> tip = arm.Forward(q);
		const Matrix<6, cartesianJoints, Real> jacobian = arm.Jacobian(q);
		ColumnVector<3, Real> force{};
		for (std::size_t axis = 0; axis < 3; axis++) {
			Real tipVelocity = Real(0);
			for (std::size_t joint = 0; joint < cartesianJoints; joint++) {
				tipVelocity += jacobian(axis, joint) * jointVelocity.elements[joint];
			}

			const Real value = desiredMass * referenceAcceleration.elements[axis]
				- desiredDamping * (tipVelocity - referenceVelocity.elements[axis])
				- stiffness * (tip(axis, 3) - referencePosition.elements[axis]);
			force.elements[axis] = Limit(value);
		}

		ColumnVector<cartesianJoints, Real> torque{};
		for (std::size_t joint = 0; joint < cartesianJoints; joint++) {
			for (std::size_t axis = 0; axis < 3; axis++) {
				torque.elements[joint] += jacobian(axis, joint) * force.elements[axis];
			}
		}

		return torque;
	}


private:
	Real Limit(Real value) const {
		if constexpr (saturated) {
			if (value > saturation.limit) {
				return saturation.limit;
			}

			if (value < -saturation.limit) {
				return -saturation.limit;
			}
		}

		return value;
	}
};


}
