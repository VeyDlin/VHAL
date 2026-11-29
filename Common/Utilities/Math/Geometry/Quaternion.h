#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <Utilities/Math/Matrix/Matrix.h>
#include <Utilities/Math/SquareRoot.h>


// A rotation as an angle about an axis. The angle is in radians, in [0, pi] when it comes from a unit quaternion. The axis is a unit
// vector, or the zero vector for the identity.
template<MatrixScalar T>
struct AxisAngle {
	ColumnVector<3, T> axis;
	T angle = T{0};
};


// A quaternion w + x i + y j + z k, scalar first, with the Hamilton product (Kuipers, Quaternions and Rotation Sequences, 1999).
// A rotation uses a unit quaternion. The default value is the identity rotation.
template<MatrixScalar T>
struct Quaternion {
	// Slerp uses the normalized linear interpolation above this dot product, where sin(angle) is too small to divide by.
	static constexpr double SlerpLinearDotThreshold = 0.9995;

	T w = T{1};
	T x = T{0};
	T y = T{0};
	T z = T{0};

	constexpr Quaternion operator*(const Quaternion& other) const {
		return Quaternion{
			w * other.w - x * other.x - y * other.y - z * other.z,
			w * other.x + x * other.w + y * other.z - z * other.y,
			w * other.y - x * other.z + y * other.w + z * other.x,
			w * other.z + x * other.y - y * other.x + z * other.w
		};
	}

	constexpr Quaternion Conjugate() const {
		return Quaternion{w, -x, -y, -z};
	}

	constexpr T Dot(const Quaternion& other) const {
		return w * other.w + x * other.x + y * other.y + z * other.z;
	}

	constexpr T NormSquared() const {
		return Dot(*this);
	}

	// The Euclidean norm. The components are divided by the largest magnitude before their squares are summed, so a quaternion with tiny
	// components does not underflow.
	T Norm() const {
		T largest = std::max(std::max(std::abs(w), std::abs(x)), std::max(std::abs(y), std::abs(z)));
		if (largest == T{0}) {
			return T{0};
		}

		T scaledW = w / largest;
		T scaledX = x / largest;
		T scaledY = y / largest;
		T scaledZ = z / largest;
		return largest * SquareRoot(scaledW * scaledW + scaledX * scaledX + scaledY * scaledY + scaledZ * scaledZ);
	}

	// The unit quaternion in the direction of this one. The zero quaternion gives the identity. The components are divided by the largest
	// magnitude before their squares are summed, so a quaternion with tiny components does not underflow.
	Quaternion Normalized() const {
		T largest = std::max(std::max(std::abs(w), std::abs(x)), std::max(std::abs(y), std::abs(z)));
		if (largest == T{0}) {
			return Quaternion{};
		}

		Quaternion scaled{w / largest, x / largest, y / largest, z / largest};
		T length = scaled.Norm();
		return Quaternion{scaled.w / length, scaled.x / length, scaled.y / length, scaled.z / length};
	}

	// The vector rotated by this unit quaternion, computed as v + 2w (u x v) + 2u x (u x v) with u = (x, y, z).
	constexpr ColumnVector<3, T> Rotate(const ColumnVector<3, T>& vector) const {
		T vx = vector.elements[0];
		T vy = vector.elements[1];
		T vz = vector.elements[2];

		T cx = y * vz - z * vy;
		T cy = z * vx - x * vz;
		T cz = x * vy - y * vx;

		T dx = y * cz - z * cy;
		T dy = z * cx - x * cz;
		T dz = x * cy - y * cx;

		ColumnVector<3, T> result;
		result.elements[0] = vx + T{2} * w * cx + T{2} * dx;
		result.elements[1] = vy + T{2} * w * cy + T{2} * dy;
		result.elements[2] = vz + T{2} * w * cz + T{2} * dz;
		return result;
	}

	// The unit quaternion for a rotation by angle about the axis. A zero axis gives the identity.
	// The axis is normalized from its components divided by the largest magnitude, so a tiny axis does not underflow.
	static Quaternion FromAxisAngle(const ColumnVector<3, T>& axis, T angle) {
		T largest = std::max(std::max(std::abs(axis.elements[0]), std::abs(axis.elements[1])), std::abs(axis.elements[2]));
		if (largest == T{0}) {
			return Quaternion{};
		}

		T scaledX = axis.elements[0] / largest;
		T scaledY = axis.elements[1] / largest;
		T scaledZ = axis.elements[2] / largest;
		T scaledLength = SquareRoot(scaledX * scaledX + scaledY * scaledY + scaledZ * scaledZ);

		T halfAngle = angle / T{2};
		T sine = std::sin(halfAngle);
		return Quaternion{
			std::cos(halfAngle),
			sine * scaledX / scaledLength,
			sine * scaledY / scaledLength,
			sine * scaledZ / scaledLength
		};
	}

	// The rotation as an angle and an axis. The sign is chosen with w >= 0, so the angle is in [0, pi] and the short arc is taken.
	// For the identity the axis is the zero vector and the angle is zero.
	AxisAngle<T> ToAxisAngle() const {
		T sign = w < T{0} ? T{-1} : T{1};
		T largest = std::max(std::max(std::abs(x), std::abs(y)), std::abs(z));

		// The length of the vector part is taken from the components divided by the largest, so a tiny vector part does not underflow.
		T vectorLength = T{0};
		if (largest > T{0}) {
			T scaledX = x / largest;
			T scaledY = y / largest;
			T scaledZ = z / largest;
			vectorLength = largest * SquareRoot(scaledX * scaledX + scaledY * scaledY + scaledZ * scaledZ);
		}

		AxisAngle<T> result;
		result.angle = T{2} * std::atan2(vectorLength, sign * w);
		if (vectorLength > T{0}) {
			result.axis.elements[0] = sign * x / vectorLength;
			result.axis.elements[1] = sign * y / vectorLength;
			result.axis.elements[2] = sign * z / vectorLength;
		}

		return result;
	}

	// The interpolation along the short arc from `from` (fraction 0) to `to` (fraction 1), Shoemake, Animating rotation with quaternion
	// curves, SIGGRAPH 1985. Nearly equal quaternions use the normalized linear interpolation.
	static Quaternion Slerp(const Quaternion& from, const Quaternion& to, T fraction) {
		Quaternion target = to;
		T cosine = from.Dot(to);
		if (cosine < T{0}) {
			target = Quaternion{-to.w, -to.x, -to.y, -to.z};
			cosine = -cosine;
		}

		if (cosine > static_cast<T>(SlerpLinearDotThreshold)) {
			Quaternion linear{
				from.w + (target.w - from.w) * fraction,
				from.x + (target.x - from.x) * fraction,
				from.y + (target.y - from.y) * fraction,
				from.z + (target.z - from.z) * fraction
			};
			return linear.Normalized();
		}

		T omega = std::acos(cosine);
		T sineOmega = std::sin(omega);
		T fromWeight = std::sin((T{1} - fraction) * omega) / sineOmega;
		T toWeight = std::sin(fraction * omega) / sineOmega;
		return Quaternion{
			from.w * fromWeight + target.w * toWeight,
			from.x * fromWeight + target.x * toWeight,
			from.y * fromWeight + target.y * toWeight,
			from.z * fromWeight + target.z * toWeight
		};
	}
};
