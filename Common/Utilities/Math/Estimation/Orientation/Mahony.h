#pragma once
#include <Utilities/CompileTime/OptionalStage.h>
#include <Utilities/CompileTime/Require.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Math/Estimation/Builder.h>
#include <Utilities/Math/Estimation/Orientation/Vector3.h>
#include <Utilities/Math/Geometry/Quaternion.h>
#include <Utilities/Math/Matrix/Matrix.h>
#include <Utilities/Math/Setters.h>
#include <Utilities/Result/ResultStatus.h>
#include <cmath>
#include <concepts>
#include <limits>


// Mahony's explicit complementary filter on the rotation group, as a quaternion. The attitude q maps the body frame to the earth frame.
// The earth references are gravity (0, 0, 1) and, with the magnetometer, the horizontal part of the field with its vertical part, in the
// earth frame, from the measured field rotated by q. The measured directions are the normalized accelerometer and magnetometer, and the
// estimated directions are the references taken into the body by the conjugate of q. With unit weights the correction is
//
//     omega_mes = a x v_a + m x v_m          (the magnetometer term only with the module; Mahony 2008, eq. 32c, k_i = 1)
//
// and the rate that drives the attitude is omega = gyro - bias + k_P omega_mes, with the quaternion kinematics q' = q x (0, omega) / 2
// (Mahony 2008, eqs. 45 and 48b). The bias, with the GyroBias module, is estimated as bias' = -k_I omega_mes (eq. 48c). The step is the
// explicit Euler step of these equations with the renormalization of the quaternion (Mahony 2008, Section VI).
//
// The correction of eq. 48a in the quaternion form carries a factor 1/2 in front of the sum that eq. 32c does not. The filter here uses
// the matrix form (eq. 32c) so that the gain k_P has the meaning derived below: for a small tilt error theta about one axis the correction
// is k_P theta. The test derives it.
//
// Without the magnetometer, the yaw is not observed (Mahony 2008, Corollary 5.2): the accelerometer fixes the tilt only.
//
// The estimator's rule for the accelerometer: a zero, NaN or infinite accelerometer norm skips the whole update, and the attitude is kept.
// A zero, NaN or infinite magnetometer norm skips the magnetometer term for that tick. A gyro sample with a NaN or infinite component
// skips the whole update, so that the attitude and the bias, which Reset keeps, never hold a NaN.
//
// The builder is a chain of module calls. Gains(proportional, integral) is required with the proportional gain above zero;
// GyroBias() and Magnetometer() are optional. The integral gain must be zero without GyroBias, where it would have no effect. Every
// message starts with "Mahony: ".
namespace Estimation {


// The configuration of a Mahony filter. The number type is a floating type. Each module is a type, so a builder without a module has
// no code and no field for it.
template<std::floating_point T, bool Bias = false, bool Mag = false>
struct MahonyBuilder {
	using Type = T;

	static constexpr bool hasBias = Bias;
	static constexpr bool hasMagnetometer = Mag;

	T proportional = T(0);
	T integral = T(0);
	bool given = false;

	// The gains of the loop, in rad/s and rad/s^2. The integral gain is used with GyroBias() only.
	constexpr MahonyBuilder<T, Bias, Mag> Gains(T proportionalGain, T integralGain) const {
		return MahonyBuilder<T, Bias, Mag>{ proportionalGain, integralGain, true };
	}


	// The gyro bias module: the bias is estimated by the integral term, and the rate is corrected by it.
	constexpr MahonyBuilder<T, true, Mag> GyroBias() const requires (!Bias) {
		return MahonyBuilder<T, true, Mag>{ proportional, integral, given };
	}


	// The magnetometer module: the yaw is corrected by the field's horizontal direction in the earth frame.
	constexpr MahonyBuilder<T, Bias, true> Magnetometer() const requires (!Mag) {
		return MahonyBuilder<T, Bias, true>{ proportional, integral, given };
	}


	// The rules between the modules, checked on the finished builder.
	constexpr void Check() const {
		Require<"Mahony: Gains(proportional, integral) is required, with the proportional gain above zero">(given && proportional > T(0));
		Require<"Mahony: the proportional gain must be finite">(proportional < std::numeric_limits<T>::infinity());
		Require<"Mahony: the integral gain must be zero or more">(integral >= T(0));
		Require<"Mahony: the integral gain must be finite">(integral < std::numeric_limits<T>::infinity());
		Require<"Mahony: the integral gain needs GyroBias(): without the bias module it has no effect">(Bias || integral == T(0));
	}
};


namespace MahonyDetail {


// The estimated bias of the gyro, in rad/s. A value of zero size without the module.
template<typename Type>
struct Bias {
	ColumnVector<3, Type> value{};
};


}


// A Mahony filter whose configuration is the builder returned by Make: Mahony<+[] { return MahonyBuilder<float>().Gains(1.0f, 0.0f);
// }>. Update takes the gyro rate in rad/s, the accelerometer, and with the magnetometer the magnetic field, once per tick, and dt in
// seconds.
template<auto (*Make)()>
class Mahony {
	using Config = decltype(Make());
	using Type = typename Config::Type;

	static constexpr bool hasBias = Config::hasBias;
	static constexpr bool hasMagnetometer = Config::hasMagnetometer;
	static constexpr Config config = Checked(Make());

	Quaternion<Type> attitude{};
	ColumnVector<3, Type> correction{};
	Type proportional = config.proportional;
	Type integral = config.integral;

	[[no_unique_address]] OptionalStage<hasBias, MahonyDetail::Bias<Type>> gyroBias;


public:
	// The attitude, the body to earth quaternion, for the next tick.
	Quaternion<Type> Attitude() const {
		return attitude;
	}


	// The correction omega_mes of the last tick, in rad/s.
	ColumnVector<3, Type> Correction() const {
		return correction;
	}


	// The estimated gyro bias in rad/s. Declared only with the GyroBias module.
	ColumnVector<3, Type> Bias() const requires (hasBias) {
		return gyroBias.value;
	}


	Type ProportionalGain() const {
		return proportional;
	}


	Type IntegralGain() const {
		return integral;
	}


	// Sets the attitude and clears the correction. The bias is kept (ResetBias clears it).
	void Reset(const Quaternion<Type>& value) {
		attitude = value.Normalized();
		correction = Vector3::Make<Type>(Type(0), Type(0), Type(0));
	}


	// Clears the estimated bias. Declared only with the GyroBias module.
	void ResetBias() requires (hasBias) {
		gyroBias.value = Vector3::Make<Type>(Type(0), Type(0), Type(0));
	}


	// One tick without the magnetometer: the gyro rate in rad/s, the accelerometer in any unit, and dt in seconds.
	void Update(const ColumnVector<3, Type>& gyro, const ColumnVector<3, Type>& accel, Type dt) requires (!hasMagnetometer) {
		ColumnVector<3, Type> term{};
		if (!AccelerometerTerm(accel, term)) {
			return;
		}
		Step(gyro, term, dt);
	}


	// One tick with the magnetometer: the gyro rate, the accelerometer and the magnetic field, in any unit of each, and dt in seconds.
	void Update(const ColumnVector<3, Type>& gyro, const ColumnVector<3, Type>& accel, const ColumnVector<3, Type>& mag, Type dt)
		requires (hasMagnetometer) {
		ColumnVector<3, Type> term{};
		if (!AccelerometerTerm(accel, term)) {
			return;
		}
		Step(gyro, Vector3::Add<Type>(term, MagnetometerTerm(mag)), dt);
	}


	// The gains. A proportional gain that is not above zero, a negative integral gain, a NaN, and an integral gain without the GyroBias
	// module are refused with invalidParameter, and so is a proportional gain that is above zero in F but rounds to zero in the filter's
	// type. An infinite gain is refused with outOfRange. A refused value keeps the old gains.
	template<std::floating_point F>
	ResultStatus SetGains(F proportionalGain, F integralGain) {
		if (!(proportionalGain > F(0)) || !(integralGain >= F(0))) {
			return ResultStatus::invalidParameter;
		}
		if (!hasBias && integralGain != F(0)) {
			return ResultStatus::invalidParameter;
		}
		if (!Setters::ValueFits<Type>(proportionalGain) || !Setters::ValueFits<Type>(integralGain)) {
			return ResultStatus::outOfRange;
		}
		const Type storedProportional = static_cast<Type>(proportionalGain);
		if (!(storedProportional > Type(0))) {
			return ResultStatus::invalidParameter;
		}
		proportional = storedProportional;
		integral = static_cast<Type>(integralGain);
		return ResultStatus::ok;
	}


private:
	// One step of the attitude and the bias, given the correction of this tick.
	void Step(const ColumnVector<3, Type>& gyro, const ColumnVector<3, Type>& omegaMes, Type dt) {
		if (!GyroIsFinite(gyro)) {
			return;
		}

		correction = omegaMes;
		ColumnVector<3, Type> rate = Vector3::Add<Type>(gyro, Vector3::Scale<Type>(omegaMes, proportional));
		if constexpr (hasBias) {
			rate = Vector3::Add<Type>(rate, Vector3::Scale<Type>(gyroBias.value, Type(-1)));
			gyroBias.value = Vector3::Add<Type>(gyroBias.value, Vector3::Scale<Type>(omegaMes, -integral * dt));
		}

		const Quaternion<Type> spin = attitude * Quaternion<Type>{ Type(0), rate.elements[0], rate.elements[1], rate.elements[2] };
		const Type half = Type(0.5) * dt;
		attitude = Quaternion<Type>{
			attitude.w + half * spin.w,
			attitude.x + half * spin.x,
			attitude.y + half * spin.y,
			attitude.z + half * spin.z
		}.Normalized();
	}


	// A norm that can divide the sample: above zero and finite. A zero, NaN or infinite norm skips the sample.
	static bool IsSample(Type norm) {
		return norm > Type(0) && norm <= std::numeric_limits<Type>::max();
	}


	// A gyro sample with a component that is not a number or is infinite skips the update: it would make the attitude and the bias NaN,
	// and Reset keeps the bias. A finite component times zero is zero, and a NaN or an infinite one is not, so the sum is zero only when
	// every component is finite.
	static bool GyroIsFinite(const ColumnVector<3, Type>& gyro) {
		const Type zero = gyro.elements[0] * Type(0) + gyro.elements[1] * Type(0) + gyro.elements[2] * Type(0);
		return zero == Type(0);
	}


	// The accelerometer term: the measured gravity direction crossed with its estimate in the body. Returns false when the norm is zero,
	// not a number or infinite, and the update is skipped.
	bool AccelerometerTerm(const ColumnVector<3, Type>& accel, ColumnVector<3, Type>& term) const {
		const Type norm = Vector3::Length<Type>(accel);
		if (!IsSample(norm)) {
			return false;
		}
		const ColumnVector<3, Type> measured = Vector3::Scale<Type>(accel, Type(1) / norm);
		const ColumnVector<3, Type> estimated = attitude.Conjugate().Rotate(Vector3::Make<Type>(Type(0), Type(0), Type(1)));
		term = Vector3::Cross<Type>(measured, estimated);
		return true;
	}


	// The magnetometer term: the measured field's direction crossed with the estimate of the reference, which is the horizontal part of
	// the field in the earth frame. Skipped, with a zero term, when the norm is zero, not a number or infinite.
	ColumnVector<3, Type> MagnetometerTerm(const ColumnVector<3, Type>& mag) const {
		const Type norm = Vector3::Length<Type>(mag);
		if (!IsSample(norm)) {
			return Vector3::Make<Type>(Type(0), Type(0), Type(0));
		}
		const ColumnVector<3, Type> measured = Vector3::Scale<Type>(mag, Type(1) / norm);
		const ColumnVector<3, Type> field = attitude.Rotate(measured);
		const Type horizontal = SquareRoot<Type>(field.elements[0] * field.elements[0] + field.elements[1] * field.elements[1]);
		const ColumnVector<3, Type> reference = Vector3::Make<Type>(horizontal, Type(0), field.elements[2]);
		const ColumnVector<3, Type> estimated = attitude.Conjugate().Rotate(reference);
		return Vector3::Cross<Type>(measured, estimated);
	}
};


}
