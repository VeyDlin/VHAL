#include <Utilities/Math/Geometry/Euler.h>
#include <Utilities/Math/Geometry/Rotation.h>
#include <VhalCheck.h>
#include <cmath>
#include <limits>
#include <numbers>


// Host tests of the ZYX angles: a round trip of (30, -20, 10) degrees through the quaternion, the single-axis angles, the gimbal lock at
// pitch pi / 2 and -pi / 2 (roll zero, the same rotation), the rotation kept inside the band around the lock, and the float conversion
// within single precision.


namespace {


double Radians(double degrees) {
	return degrees * std::numbers::pi / 180.0;
}


// The rotation of two quaternions is compared through their matrices, so that q and -q are one rotation.
void CheckSameRotation(const Quaternion<double>& actual, const Quaternion<double>& expected) {
	Matrix<3, 3, double> left = ToRotationMatrix(actual);
	Matrix<3, 3, double> right = ToRotationMatrix(expected);
	for (std::size_t index = 0; index < 9; index++) {
		VHAL_CHECK_NEAR(left.elements[index], right.elements[index], 1e-12);
	}
}


// (yaw, pitch, roll) = (30, -20, 10) degrees: the quaternion gives back the same three angles.
void CheckRoundTrip() {
	EulerZyx<double> angles;
	angles.yaw = Radians(30.0);
	angles.pitch = Radians(-20.0);
	angles.roll = Radians(10.0);

	Quaternion<double> attitude = FromEulerZyx(angles);
	VHAL_CHECK_NEAR(attitude.Norm(), 1.0, 1e-12);

	EulerZyx<double> back = ToEulerZyx(attitude);
	VHAL_CHECK_NEAR(back.yaw, angles.yaw, 1e-12);
	VHAL_CHECK_NEAR(back.pitch, angles.pitch, 1e-12);
	VHAL_CHECK_NEAR(back.roll, angles.roll, 1e-12);
}


// A yaw alone is a turn about z: the quaternion is (cos(yaw / 2), 0, 0, sin(yaw / 2)).
void CheckYawAlone() {
	EulerZyx<double> angles;
	angles.yaw = 0.5;
	Quaternion<double> attitude = FromEulerZyx(angles);
	VHAL_CHECK_NEAR(attitude.w, std::cos(0.25), 1e-12);
	VHAL_CHECK_NEAR(attitude.z, std::sin(0.25), 1e-12);
	VHAL_CHECK_NEAR(attitude.x, 0.0, 1e-12);
	VHAL_CHECK_NEAR(attitude.y, 0.0, 1e-12);
}


// At pitch pi / 2 the roll and the yaw are one rotation. The conversion gives roll zero and the same rotation, and reports the lock as
// pitch pi / 2. The same holds at -pi / 2.
void CheckGimbalLock() {
	double pitches[] = { std::numbers::pi / 2.0, -std::numbers::pi / 2.0 };
	for (double pitch : pitches) {
		EulerZyx<double> angles;
		angles.yaw = 0.3;
		angles.pitch = pitch;
		angles.roll = 0.7;

		Quaternion<double> attitude = FromEulerZyx(angles);
		EulerZyx<double> lock = ToEulerZyx(attitude);
		VHAL_CHECK_NEAR(lock.pitch, pitch, 1e-12);
		VHAL_CHECK_NEAR(lock.roll, 0.0, 1e-12);
		CheckSameRotation(FromEulerZyx(lock), attitude);
	}
}


// The angle of the relative rotation of two quaternions, in double. The vector part is used, so the angle is accurate near zero.
template<typename T>
double RotationError(const Quaternion<T>& actual, const Quaternion<T>& expected) {
	Quaternion<double> left{
		static_cast<double>(actual.w),
		static_cast<double>(actual.x),
		static_cast<double>(actual.y),
		static_cast<double>(actual.z)
	};
	Quaternion<double> right{
		static_cast<double>(expected.w),
		static_cast<double>(expected.x),
		static_cast<double>(expected.y),
		static_cast<double>(expected.z)
	};
	Quaternion<double> relative = left.Conjugate() * right;
	double vectorNorm = std::sqrt(relative.x * relative.x + relative.y * relative.y + relative.z * relative.z);
	return 2.0 * std::atan2(vectorNorm, std::abs(relative.w));
}


// Inside the band around the lock, at distances from pi / 2 below the band's half-width and at 90 percent of it, both signs of pitch:
// the rotation is kept to within the distance of the input pitch from pi / 2, plus sixteen machine epsilons. The rotation is compared,
// not the angles: the rounding of the computed sine can move the edge of the band by a few epsilons, so roll is not always zero there.
template<typename T>
void CheckInsideGimbalBand() {
	T epsilon = std::numeric_limits<T>::epsilon();
	double band = 2.0 * std::sqrt(static_cast<double>(epsilon));
	double distances[] = { 0.0, band / 4.0, band / 2.0, band * 0.9 };
	double signs[] = { 1.0, -1.0 };
	T rolls[] = { static_cast<T>(-2.5), static_cast<T>(-0.5), static_cast<T>(0.7), static_cast<T>(2.0) };
	for (double distance : distances) {
		for (double sign : signs) {
			for (T roll : rolls) {
				EulerZyx<T> angles;
				angles.yaw = static_cast<T>(0.3);
				angles.pitch = static_cast<T>(sign * (std::numbers::pi / 2.0 - distance));
				angles.roll = roll;

				Quaternion<T> attitude = FromEulerZyx(angles);
				EulerZyx<T> lock = ToEulerZyx(attitude);

				// The distance is taken from the pitch that was rounded into T, not from the requested one.
				double actualDistance = std::abs(std::numbers::pi / 2.0 - std::abs(static_cast<double>(angles.pitch)));
				double error = RotationError(FromEulerZyx(lock), attitude);
				VHAL_CHECK(error <= actualDistance + 16.0 * static_cast<double>(epsilon));
			}
		}
	}
}


// The conversion in float: the round trip holds within single precision.
void CheckFloatRoundTrip() {
	EulerZyx<float> angles;
	angles.yaw = 0.5f;
	angles.pitch = -0.3f;
	angles.roll = 0.2f;

	Quaternion<float> attitude = FromEulerZyx(angles);
	EulerZyx<float> back = ToEulerZyx(attitude);
	VHAL_CHECK_NEAR(back.yaw, 0.5, 1e-5);
	VHAL_CHECK_NEAR(back.pitch, -0.3, 1e-5);
	VHAL_CHECK_NEAR(back.roll, 0.2, 1e-5);
}


}


int main() {
	CheckRoundTrip();
	CheckYawAlone();
	CheckGimbalLock();
	CheckInsideGimbalBand<double>();
	CheckInsideGimbalBand<float>();
	CheckFloatRoundTrip();
	return VhalCheck::Finish("Euler");
}
