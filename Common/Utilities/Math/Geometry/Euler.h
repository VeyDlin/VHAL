#pragma once
#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <Utilities/Math/Geometry/Quaternion.h>


// Tait-Bryan angles in the ZYX order, intrinsic: the rotation is Rz(yaw) Ry(pitch) Rx(roll), in radians (Diebel, Representing
// Attitude: Euler Angles, Unit Quaternions, and Rotation Vectors, 2006). Other sequences are not provided.
template<MatrixScalar T>
struct EulerZyx {
	T yaw = T{0};
	T pitch = T{0};
	T roll = T{0};
};


// The ZYX angles of a unit quaternion. Near gimbal lock (|sin(pitch)| >= 1 - 2 eps, so |pitch| is within about 2 sqrt(eps) of pi / 2)
// roll is set to zero and the whole rotation is given to yaw. The test is made on the sine computed from the quaternion, so rounding
// moves this edge by a few epsilons. The rotation is kept to within the distance of pitch from pi / 2, plus a few machine epsilons,
// either way; the caller can compare pitch with pi / 2 to see the lock.
template<MatrixScalar T>
EulerZyx<T> ToEulerZyx(const Quaternion<T>& q) {
	T sinePitch = std::clamp(T{2} * (q.w * q.y - q.z * q.x), T{-1}, T{1});

	EulerZyx<T> result;
	if (std::abs(sinePitch) >= T{1} - T{2} * std::numeric_limits<T>::epsilon()) {
		// With roll zero, the second column of the rotation matrix is (R01, R11) and its angle is yaw + (pi / 2), for either pitch sign.
		T r01 = T{2} * (q.x * q.y - q.w * q.z);
		T r11 = T{1} - T{2} * (q.x * q.x + q.z * q.z);
		result.pitch = sinePitch > T{0} ? std::numbers::pi_v<T> / T{2} : -std::numbers::pi_v<T> / T{2};
		result.yaw = std::atan2(r11, r01) - std::numbers::pi_v<T> / T{2};
		result.roll = T{0};
		return result;
	}

	result.roll = std::atan2(T{2} * (q.w * q.x + q.y * q.z), T{1} - T{2} * (q.x * q.x + q.y * q.y));
	result.pitch = std::asin(sinePitch);
	result.yaw = std::atan2(T{2} * (q.w * q.z + q.x * q.y), T{1} - T{2} * (q.y * q.y + q.z * q.z));
	return result;
}


// The unit quaternion of ZYX angles: the product of the half-angle rotations about z, then y, then x.
template<MatrixScalar T>
Quaternion<T> FromEulerZyx(const EulerZyx<T>& angles) {
	T halfYaw = angles.yaw / T{2};
	T halfPitch = angles.pitch / T{2};
	T halfRoll = angles.roll / T{2};

	T cosYaw = std::cos(halfYaw);
	T sinYaw = std::sin(halfYaw);
	T cosPitch = std::cos(halfPitch);
	T sinPitch = std::sin(halfPitch);
	T cosRoll = std::cos(halfRoll);
	T sinRoll = std::sin(halfRoll);

	return Quaternion<T>{
		cosRoll * cosPitch * cosYaw + sinRoll * sinPitch * sinYaw,
		sinRoll * cosPitch * cosYaw - cosRoll * sinPitch * sinYaw,
		cosRoll * sinPitch * cosYaw + sinRoll * cosPitch * sinYaw,
		cosRoll * cosPitch * sinYaw - sinRoll * sinPitch * cosYaw
	};
}
