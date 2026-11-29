#pragma once
#include <cmath>
#include <cstddef>
#include <limits>
#include <Utilities/Math/Geometry/Quaternion.h>
#include <Utilities/Math/Matrix/Matrix.h>
#include <Utilities/Math/SquareRoot.h>
#include <Utilities/Math/Trig.h>


// The rotation matrix of a unit quaternion, the standard formula (Kuipers, Quaternions and Rotation Sequences, 1999, section 5.4).
template<MatrixScalar T>
constexpr Matrix<3, 3, T> ToRotationMatrix(const Quaternion<T>& q) {
	T xx = q.x * q.x;
	T yy = q.y * q.y;
	T zz = q.z * q.z;
	T xy = q.x * q.y;
	T xz = q.x * q.z;
	T yz = q.y * q.z;
	T wx = q.w * q.x;
	T wy = q.w * q.y;
	T wz = q.w * q.z;

	Matrix<3, 3, T> result;
	result(0, 0) = T{1} - T{2} * (yy + zz);
	result(0, 1) = T{2} * (xy - wz);
	result(0, 2) = T{2} * (xz + wy);
	result(1, 0) = T{2} * (xy + wz);
	result(1, 1) = T{1} - T{2} * (xx + zz);
	result(1, 2) = T{2} * (yz - wx);
	result(2, 0) = T{2} * (xz - wy);
	result(2, 1) = T{2} * (yz + wx);
	result(2, 2) = T{1} - T{2} * (xx + yy);
	return result;
}


// The unit quaternion of a rotation matrix (Shepperd, J. Guidance and Control, 1978). The largest of the trace and the diagonal terms
// chooses the component that is computed directly, so the square root is well conditioned. The result is q or -q.
template<MatrixScalar T>
Quaternion<T> FromRotationMatrix(const Matrix<3, 3, T>& rotation) {
	T trace = rotation(0, 0) + rotation(1, 1) + rotation(2, 2);
	Quaternion<T> result;

	if (trace >= rotation(0, 0) && trace >= rotation(1, 1) && trace >= rotation(2, 2)) {
		T scale = SquareRoot(T{1} + trace) * T{2};
		result.w = scale / T{4};
		result.x = (rotation(2, 1) - rotation(1, 2)) / scale;
		result.y = (rotation(0, 2) - rotation(2, 0)) / scale;
		result.z = (rotation(1, 0) - rotation(0, 1)) / scale;
	} else if (rotation(0, 0) >= rotation(1, 1) && rotation(0, 0) >= rotation(2, 2)) {
		T scale = SquareRoot(T{1} + rotation(0, 0) - rotation(1, 1) - rotation(2, 2)) * T{2};
		result.w = (rotation(2, 1) - rotation(1, 2)) / scale;
		result.x = scale / T{4};
		result.y = (rotation(0, 1) + rotation(1, 0)) / scale;
		result.z = (rotation(0, 2) + rotation(2, 0)) / scale;
	} else if (rotation(1, 1) >= rotation(2, 2)) {
		T scale = SquareRoot(T{1} + rotation(1, 1) - rotation(0, 0) - rotation(2, 2)) * T{2};
		result.w = (rotation(0, 2) - rotation(2, 0)) / scale;
		result.x = (rotation(0, 1) + rotation(1, 0)) / scale;
		result.y = scale / T{4};
		result.z = (rotation(1, 2) + rotation(2, 1)) / scale;
	} else {
		T scale = SquareRoot(T{1} + rotation(2, 2) - rotation(0, 0) - rotation(1, 1)) * T{2};
		result.w = (rotation(1, 0) - rotation(0, 1)) / scale;
		result.x = (rotation(0, 2) + rotation(2, 0)) / scale;
		result.y = (rotation(1, 2) + rotation(2, 1)) / scale;
		result.z = scale / T{4};
	}

	return result;
}


// The unit quaternion of a rotation vector omega: the angle is |omega| and the axis is omega / |omega| (Murray, Li and Sastry, A
// Mathematical Introduction to Robotic Manipulation, 1994, chapter 2). Below an angle of the square root of the machine epsilon of T the
// series (1, omega / 2) is used: there the cosine is one and sin(angle / 2) / angle is one half to the precision of T.
template<MatrixScalar T>
Quaternion<T> SO3Exp(const ColumnVector<3, T>& omega) {
	T angle = SquareRoot(
		omega.elements[0] * omega.elements[0] +
		omega.elements[1] * omega.elements[1] +
		omega.elements[2] * omega.elements[2]);
	if (angle < SquareRoot(std::numeric_limits<T>::epsilon())) {
		return Quaternion<T>{
			T{1},
			omega.elements[0] / T{2},
			omega.elements[1] / T{2},
			omega.elements[2] / T{2}
		};
	}

	T halfAngle = angle / T{2};
	T scale = Sin(halfAngle) / angle;
	return Quaternion<T>{
		Cos(halfAngle),
		omega.elements[0] * scale,
		omega.elements[1] * scale,
		omega.elements[2] * scale
	};
}


// The rotation vector of a unit quaternion, the inverse of SO3Exp: the angle times the axis of the short arc, so |omega| is in [0, pi].
template<MatrixScalar T>
ColumnVector<3, T> SO3Log(const Quaternion<T>& q) {
	AxisAngle<T> turn = q.ToAxisAngle();
	return turn.axis * turn.angle;
}
