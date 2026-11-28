#include <Utilities/Math/Geometry/Rotation.h>
#include <VhalCheck.h>
#include <cmath>
#include <numbers>


// Host tests of the rotation matrix and the SO(3) functions: the matrix of a quarter turn about z, the round trip through the matrix for
// the four branches of Shepperd's method and for several general quaternions, and the exponential and logarithm of a rotation vector.


namespace {


Quaternion<double> Make(double w, double x, double y, double z) {
	return Quaternion<double>{w, x, y, z};
}


ColumnVector<3, double> Vector3(double x, double y, double z) {
	ColumnVector<3, double> result;
	result.elements[0] = x;
	result.elements[1] = y;
	result.elements[2] = z;
	return result;
}


// The quaternion q or -q, whichever is the same rotation with the same sign of w, is compared with the expected one.
void CheckSameRotation(const Quaternion<double>& actual, const Quaternion<double>& expected) {
	double sign = actual.Dot(expected) < 0.0 ? -1.0 : 1.0;
	VHAL_CHECK_NEAR(actual.w, sign * expected.w, 1e-12);
	VHAL_CHECK_NEAR(actual.x, sign * expected.x, 1e-12);
	VHAL_CHECK_NEAR(actual.y, sign * expected.y, 1e-12);
	VHAL_CHECK_NEAR(actual.z, sign * expected.z, 1e-12);
}


// The quarter turn about z has the matrix [[0, -1, 0], [1, 0, 0], [0, 0, 1]].
void CheckQuarterTurnMatrix() {
	Quaternion<double> quarter = Quaternion<double>::FromAxisAngle(Vector3(0.0, 0.0, 1.0), std::numbers::pi / 2.0);
	Matrix<3, 3, double> rotation = ToRotationMatrix(quarter);
	VHAL_CHECK_NEAR(rotation(0, 0), 0.0, 1e-12);
	VHAL_CHECK_NEAR(rotation(0, 1), -1.0, 1e-12);
	VHAL_CHECK_NEAR(rotation(1, 0), 1.0, 1e-12);
	VHAL_CHECK_NEAR(rotation(1, 1), 0.0, 1e-12);
	VHAL_CHECK_NEAR(rotation(2, 2), 1.0, 1e-12);
}


// Each branch of Shepperd's method is taken by one of these quaternions: the identity and a small turn take the trace branch, a half turn
// about x, y and z take the x, y and z branches, and the general unit quaternions take whichever branch their largest term selects.
void CheckRoundTripBranches() {
	CheckSameRotation(FromRotationMatrix(ToRotationMatrix(Make(1.0, 0.0, 0.0, 0.0))), Make(1.0, 0.0, 0.0, 0.0));
	CheckSameRotation(FromRotationMatrix(ToRotationMatrix(Make(std::cos(0.05), std::sin(0.05), 0.0, 0.0))), Make(std::cos(0.05), std::sin(0.05), 0.0, 0.0));
	CheckSameRotation(FromRotationMatrix(ToRotationMatrix(Make(0.0, 1.0, 0.0, 0.0))), Make(0.0, 1.0, 0.0, 0.0));
	CheckSameRotation(FromRotationMatrix(ToRotationMatrix(Make(0.0, 0.0, 1.0, 0.0))), Make(0.0, 0.0, 1.0, 0.0));
	CheckSameRotation(FromRotationMatrix(ToRotationMatrix(Make(0.0, 0.0, 0.0, 1.0))), Make(0.0, 0.0, 0.0, 1.0));

	Quaternion<double> samples[] = {
		Make(1.0, 2.0, 3.0, 4.0).Normalized(),
		Make(-0.2, 0.5, 0.1, -0.8).Normalized(),
		Make(0.7, -0.1, 0.6, 0.2).Normalized(),
		Make(0.1, 0.2, -0.9, 0.3).Normalized()
	};
	for (const Quaternion<double>& sample : samples) {
		CheckSameRotation(FromRotationMatrix(ToRotationMatrix(sample)), sample);
	}
}


// SO3Exp of a quarter turn about z is (cos 45, 0, 0, sin 45), and SO3Log returns the rotation vector again for |omega| < pi - 0.1.
void CheckSO3ExpAndLog() {
	ColumnVector<3, double> quarterVector = Vector3(0.0, 0.0, std::numbers::pi / 2.0);
	Quaternion<double> quarter = SO3Exp(quarterVector);
	VHAL_CHECK_NEAR(quarter.w, std::cos(std::numbers::pi / 4.0), 1e-12);
	VHAL_CHECK_NEAR(quarter.z, std::sin(std::numbers::pi / 4.0), 1e-12);
	VHAL_CHECK_NEAR(quarter.x, 0.0, 1e-12);

	ColumnVector<3, double> samples[] = {
		Vector3(0.3, -0.5, 0.2),
		Vector3(1.0, 2.0, -1.5)
	};
	for (const ColumnVector<3, double>& omega : samples) {
		ColumnVector<3, double> back = SO3Log(SO3Exp(omega));
		for (std::size_t index = 0; index < 3; index++) {
			VHAL_CHECK_NEAR(back.elements[index], omega.elements[index], 1e-12);
		}
	}
}


// Near zero the series (1, omega / 2) is used, which is the first order of the exponential.
void CheckSO3ExpNearZero() {
	Quaternion<double> small = SO3Exp(Vector3(1e-9, 0.0, 0.0));
	VHAL_CHECK_NEAR(small.w, 1.0, 1e-15);
	VHAL_CHECK_NEAR(small.x, 5e-10, 1e-18);

	ColumnVector<3, double> zero = SO3Log(Make(1.0, 0.0, 0.0, 0.0));
	VHAL_CHECK_NEAR(zero.elements[0], 0.0, 1e-15);
}


// A float angle of 2e-4 is below the square root of the float epsilon, so the series is used, and it agrees with the double exponential
// within single precision.
void CheckSO3ExpFloatBelowThreshold() {
	ColumnVector<3, float> singleOmega;
	singleOmega.elements[0] = 2e-4f;
	singleOmega.elements[1] = 0.0f;
	singleOmega.elements[2] = 0.0f;
	Quaternion<float> single = SO3Exp(singleOmega);

	Quaternion<double> reference = SO3Exp(Vector3(2e-4, 0.0, 0.0));
	VHAL_CHECK_NEAR(single.w, reference.w, 1e-7);
	VHAL_CHECK_NEAR(single.x, reference.x, 1e-7);
	VHAL_CHECK_NEAR(single.y, reference.y, 1e-7);
	VHAL_CHECK_NEAR(single.z, reference.z, 1e-7);
}


// A vector part of 1e-160 in double, or 1e-23 in float, has a square that underflows, and the logarithm still gives twice the vector part.
void CheckSO3LogTinyVectorPart() {
	ColumnVector<3, double> tiny = SO3Log(Make(1.0, 0.0, 0.0, 1e-160));
	VHAL_CHECK_NEAR(tiny.elements[2] / 2e-160, 1.0, 1e-12);
	VHAL_CHECK_NEAR(tiny.elements[0], 0.0, 1e-300);

	Quaternion<float> tinyFloat{1.0f, 0.0f, 0.0f, 1e-23f};
	ColumnVector<3, float> singleTiny = SO3Log(tinyFloat);
	VHAL_CHECK_NEAR(static_cast<double>(singleTiny.elements[2]) / 2e-23, 1.0, 1e-6);
}


}


int main() {
	CheckQuarterTurnMatrix();
	CheckRoundTripBranches();
	CheckSO3ExpAndLog();
	CheckSO3ExpNearZero();
	CheckSO3LogTinyVectorPart();
	CheckSO3ExpFloatBelowThreshold();
	return VhalCheck::Finish("Rotation");
}
