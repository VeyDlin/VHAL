#include <Utilities/Math/Geometry/Euler.h>
#include <Utilities/Math/Geometry/Rotation.h>
#include <VhalCheck.h>
#include <cmath>
#include <numbers>


// Host tests of the ZYX angles: a round trip of (30, -20, 10) degrees through the quaternion, the single-axis angles, the gimbal lock at
// pitch pi / 2 and -pi / 2 (roll zero, the same rotation), and the float conversion within single precision.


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
	CheckFloatRoundTrip();
	return VhalCheck::Finish("Euler");
}
