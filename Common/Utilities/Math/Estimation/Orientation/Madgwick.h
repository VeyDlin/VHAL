#pragma once
#include <Utilities/CompileTime/BuilderFunction.h>
#include <Utilities/CompileTime/Require.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Math/Estimation/Builder.h>
#include <Utilities/Math/Estimation/Orientation/Vector3.h>
#include <Utilities/Math/Geometry/Quaternion.h>
#include <Utilities/Math/Matrix/Matrix.h>
#include <Utilities/Math/Setters.h>
#include <Utilities/Math/SquareRoot.h>
#include <Utilities/Result/ResultStatus.h>
#include <concepts>
#include <cstddef>
#include <limits>


// Madgwick's gradient-descent attitude filter, as a quaternion. The attitude q maps the body frame to the earth frame. Each tick, the gyro
// rate omega integrates the attitude, and one gradient step corrects it toward the measurements. With the accelerometer alone the
// objective is f_g(q) = R(q)^T e_z - a, and with the magnetometer the field objective f_b(q) = R(q)^T b - m, where b is the horizontal
// part of the measured field in the earth frame (Madgwick 2010, eqs. 23 to 30, 45 and 46). The gradient is grad = J_g^T f_g (+ J_b^T f_b
// with the magnetometer), eq. 34, and the update is (Madgwick 2010, eqs. 42 to 44):
//
//     q' = (1/2) q (0, omega) - beta grad / |grad|,       q <- normalize(q + q' dt)
//
// The gradient is normalized, so the correction has a fixed size beta regardless of the error, and the gain beta sets the speed of
// the correction (eq. 50: beta = sqrt(3/4) of the estimated mean gyro error). The magnetometer objective is the field's horizontal part
// in the earth frame, so the yaw is corrected as the tilt is; the stacked gradient is the sum of the two terms (the report's eq. 32 is
// read in the stacked form).
//
// The estimator's rule for the accelerometer: a zero, NaN or infinite accelerometer norm skips the whole update, and the attitude is kept.
// A zero or NaN gradient keeps the gyro integration and adds no correction. A zero, NaN or infinite magnetometer norm skips the
// magnetometer term for that tick.
//
// The builder is a chain of module calls. Beta(beta) is required; Magnetometer() is optional. Every message starts with "Madgwick: ".
namespace Estimation {


// The configuration of a Madgwick filter. The number type is a floating type. The magnetometer module is a type, so a builder without
// it has no code and no field for it.
template<std::floating_point T, bool Mag = false>
struct MadgwickBuilder {
	using Type = T;

	static constexpr bool hasMagnetometer = Mag;

	T beta = T(0);
	bool given = false;

	// The gain beta of the gradient step, zero or more. Zero is the gyro integration alone.
	constexpr MadgwickBuilder<T, Mag> Beta(T value) const {
		return MadgwickBuilder<T, Mag>{ value, true };
	}


	// The magnetometer module: the field objective joins the gradient.
	constexpr MadgwickBuilder<T, true> Magnetometer() const requires (!Mag) {
		return MadgwickBuilder<T, true>{ beta, given };
	}


	// The rules between the modules, checked on the finished builder.
	constexpr void Check() const {
		Require<"Madgwick: Beta(beta) is required, with a beta zero or more">(given && beta >= T(0));
		Require<"Madgwick: the beta must be finite">(beta < std::numeric_limits<T>::infinity());
	}
};


namespace MadgwickDetail {


// The gravity objective f_g = R(q)^T e_z - a (Madgwick 2010, eq. 25): the body's estimate of the earth's up direction, less the measured
// unit direction a.
template<std::floating_point T>
ColumnVector<3, T> GravityError(const Quaternion<T>& q, const ColumnVector<3, T>& accel) {
	const ColumnVector<3, T> up = Vector3::Make<T>(T(0), T(0), T(1));
	return Vector3::Add<T>(q.Conjugate().Rotate(up), Vector3::Scale<T>(accel, T(-1)));
}


// The Jacobian J_g = df_g / dq, 3 by 4, with the quaternion components in the order (w, x, y, z) (Madgwick 2010, eq. 26).
template<std::floating_point T>
Matrix<3, 4, T> GravityJacobian(const Quaternion<T>& q) {
	const T w = q.w;
	const T x = q.x;
	const T y = q.y;
	const T z = q.z;
	return Matrix<3, 4, T>{{
		T(-2) * y, T(2) * z, T(-2) * w, T(2) * x,
		T(2) * x, T(2) * w, T(2) * z, T(2) * y,
		T(0), T(-4) * x, T(-4) * y, T(0)
	}};
}


// The field objective f_b = R(q)^T b - m (Madgwick 2010, eq. 29), with b = (bx, 0, bz) the field in the earth frame and m the unit
// measured field in the body.
template<std::floating_point T>
ColumnVector<3, T> FieldError(const Quaternion<T>& q, const ColumnVector<3, T>& field, const ColumnVector<3, T>& mag) {
	return Vector3::Add<T>(q.Conjugate().Rotate(field), Vector3::Scale<T>(mag, T(-1)));
}


// The Jacobian J_b = df_b / dq, 3 by 4 (Madgwick 2010, eq. 30), with bx and bz the field's components.
template<std::floating_point T>
Matrix<3, 4, T> FieldJacobian(const Quaternion<T>& q, const ColumnVector<3, T>& field) {
	const T w = q.w;
	const T x = q.x;
	const T y = q.y;
	const T z = q.z;
	const T bx = field.elements[0];
	const T bz = field.elements[2];
	return Matrix<3, 4, T>{{
		T(-2) * bz * y, T(2) * bz * z, T(-4) * bx * y - T(2) * bz * w, T(-4) * bx * z + T(2) * bz * x,
		T(-2) * bx * z + T(2) * bz * x, T(2) * bx * y + T(2) * bz * w, T(2) * bx * x + T(2) * bz * z, T(-2) * bx * w + T(2) * bz * y,
		T(2) * bx * y, T(2) * bx * z - T(4) * bz * x, T(2) * bx * w - T(4) * bz * y, T(2) * bx * x
	}};
}


// The product J^T f, a quaternion-shaped column of four values (Madgwick 2010, eq. 34). The loop is written out rather than taken from the
// matrix library: the library's transpose and product cost more text on Cortex-M4 and M0+ (the Madgwick case 15 of the size table).
template<std::floating_point T>
ColumnVector<4, T> Transposed(const Matrix<3, 4, T>& jacobian, const ColumnVector<3, T>& objective) {
	ColumnVector<4, T> result{};
	for (std::size_t column = 0; column < 4; ++column) {
		T sum = T(0);
		for (std::size_t row = 0; row < 3; ++row) {
			sum += jacobian(row, column) * objective.elements[row];
		}
		result.elements[column] = sum;
	}
	return result;
}


}


// A Madgwick filter whose configuration is the builder returned by Make: Madgwick<+[] { return MadgwickBuilder<float>().Beta(0.1f);
// }>. Update takes the gyro rate in rad/s, the accelerometer, and with the magnetometer the magnetic field, once per tick, and dt in
// seconds.
template<auto Make>
requires BuilderFunction<Make>
class Madgwick {
	using Config = decltype(Make());
	using Type = typename Config::Type;

	static constexpr bool hasMagnetometer = Config::hasMagnetometer;
	static constexpr Config config = Checked(Make());

	Quaternion<Type> attitude{};
	ColumnVector<4, Type> correction{};
	Type beta = config.beta;


public:
	// The attitude, the body to earth quaternion, for the next tick.
	Quaternion<Type> Attitude() const {
		return attitude;
	}


	// The normalized gradient of the last tick, the direction the beta step moved the attitude against.
	ColumnVector<4, Type> Correction() const {
		return correction;
	}


	Type Beta() const {
		return beta;
	}


	// Sets the attitude and clears the correction.
	void Reset(const Quaternion<Type>& value) {
		attitude = value.Normalized();
		correction = ColumnVector<4, Type>{};
	}


	// One tick without the magnetometer: the gyro rate in rad/s, the accelerometer in any unit, and dt in seconds.
	void Update(const ColumnVector<3, Type>& gyro, const ColumnVector<3, Type>& accel, Type dt) requires (!hasMagnetometer) {
		ColumnVector<3, Type> unit{};
		if (!Measured(accel, unit)) {
			return;
		}
		const ColumnVector<3, Type> objective = MadgwickDetail::GravityError<Type>(attitude, unit);
		const ColumnVector<4, Type> gradient = MadgwickDetail::Transposed<Type>(MadgwickDetail::GravityJacobian<Type>(attitude), objective);
		Step(gyro, gradient, dt);
	}


	// One tick with the magnetometer: the gyro rate, the accelerometer and the magnetic field, in any unit of each, and dt in seconds.
	// A zero magnetometer norm leaves the magnetometer term out of this tick.
	void Update(const ColumnVector<3, Type>& gyro, const ColumnVector<3, Type>& accel, const ColumnVector<3, Type>& mag, Type dt)
		requires (hasMagnetometer) {
		ColumnVector<3, Type> unit{};
		if (!Measured(accel, unit)) {
			return;
		}
		const ColumnVector<3, Type> objective = MadgwickDetail::GravityError<Type>(attitude, unit);
		ColumnVector<4, Type> gradient = MadgwickDetail::Transposed<Type>(MadgwickDetail::GravityJacobian<Type>(attitude), objective);

		ColumnVector<3, Type> field{};
		if (Measured(mag, field)) {
			const ColumnVector<3, Type> inEarth = attitude.Rotate(field);
			const Type horizontal = SquareRoot<Type>(inEarth.elements[0] * inEarth.elements[0] + inEarth.elements[1] * inEarth.elements[1]);
			const ColumnVector<3, Type> reference = Vector3::Make<Type>(horizontal, Type(0), inEarth.elements[2]);
			const ColumnVector<3, Type> fieldObjective = MadgwickDetail::FieldError<Type>(attitude, reference, field);
			const ColumnVector<4, Type> fieldGradient = MadgwickDetail::Transposed<Type>(
				MadgwickDetail::FieldJacobian<Type>(attitude, reference), fieldObjective);
			for (std::size_t index = 0; index < 4; ++index) {
				gradient.elements[index] += fieldGradient.elements[index];
			}
		}
		Step(gyro, gradient, dt);
	}


	// The gain beta. A negative value is refused with invalidParameter, and a NaN or an infinite one with outOfRange. The old value stays.
	template<std::floating_point F>
	ResultStatus SetBeta(F value) {
		if (value < F(0)) {
			return ResultStatus::invalidParameter;
		}
		if (!Setters::ValueFits<Type>(value)) {
			return ResultStatus::outOfRange;
		}
		beta = static_cast<Type>(value);
		return ResultStatus::ok;
	}


private:
	// One step: the normalized gradient is the correction, and the attitude integrates the gyro rate less beta times it.
	void Step(const ColumnVector<3, Type>& gyro, const ColumnVector<4, Type>& gradient, Type dt) {
		Type length = Type(0);
		for (std::size_t index = 0; index < 4; ++index) {
			length += gradient.elements[index] * gradient.elements[index];
		}
		length = SquareRoot<Type>(length);
		correction = ColumnVector<4, Type>{};
		if (length > Type(0)) {
			for (std::size_t index = 0; index < 4; ++index) {
				correction.elements[index] = gradient.elements[index] / length;
			}
		}

		const Quaternion<Type> spin = attitude * Quaternion<Type>{ Type(0), gyro.elements[0], gyro.elements[1], gyro.elements[2] };
		const Type half = Type(0.5);
		const Quaternion<Type> rate{
			half * spin.w - beta * correction.elements[0],
			half * spin.x - beta * correction.elements[1],
			half * spin.y - beta * correction.elements[2],
			half * spin.z - beta * correction.elements[3]
		};
		attitude = Quaternion<Type>{
			attitude.w + dt * rate.w,
			attitude.x + dt * rate.x,
			attitude.y + dt * rate.y,
			attitude.z + dt * rate.z
		}.Normalized();
	}


	// The unit direction of a sample, or false when its norm is zero, not a number or infinite.
	bool Measured(const ColumnVector<3, Type>& accel, ColumnVector<3, Type>& unit) const {
		const Type norm = Vector3::Length<Type>(accel);
		if (!(norm > Type(0) && norm <= std::numeric_limits<Type>::max())) {
			return false;
		}
		unit = Vector3::Scale<Type>(accel, Type(1) / norm);
		return true;
	}
};


}
