#include <Utilities/Math/Geometry/Euler.h>
#include <Utilities/Math/Geometry/Quaternion.h>
#include <Utilities/Math/Geometry/Rotation.h>
#include <VhalCheck.h>
#include <cmath>


// The examples of the geometry wiki pages, compiled and run. Each example is the code of its page, and the values the page states are checked.


namespace {


// Quaternion.md: the members and the operations of Quaternion.
void ExampleQuaternion() {
	Quaternion<float> attitude;
	attitude.z = 0.5f;
	VHAL_CHECK_NEAR(attitude.w, 1.0, 1e-6);
	VHAL_CHECK_NEAR(attitude.z, 0.5, 1e-6);

	double threshold = Quaternion<float>::SlerpLinearDotThreshold;
	VHAL_CHECK_NEAR(threshold, 0.9995, 1e-12);

	Quaternion<double> current;
	Quaternion<double> target;
	Quaternion<double> between = current.Conjugate() * target;
	VHAL_CHECK_NEAR(between.w, 1.0, 1e-12);

	Quaternion<double> inverse = current.Conjugate();
	VHAL_CHECK_NEAR(inverse.w, 1.0, 1e-12);

	double cosine = current.Dot(target);
	VHAL_CHECK_NEAR(cosine, 1.0, 1e-12);

	double squared = target.NormSquared();
	VHAL_CHECK_NEAR(squared, 1.0, 1e-12);

	double length = target.Norm();
	VHAL_CHECK_NEAR(length, 1.0, 1e-12);

	Quaternion<float> scaled;
	scaled.w = 2.0f;
	Quaternion<float> unit = scaled.Normalized();
	VHAL_CHECK_NEAR(unit.w, 1.0, 1e-6);

	Quaternion<float> identityAttitude;
	ColumnVector<3, float> sensorAxis;
	sensorAxis.elements[0] = 1.0f;
	ColumnVector<3, float> worldAxis = identityAttitude.Rotate(sensorAxis);
	VHAL_CHECK_NEAR(worldAxis.elements[0], 1.0, 1e-6);

	ColumnVector<3, double> up;
	up.elements[2] = 1.0;
	Quaternion<double> quarter = Quaternion<double>::FromAxisAngle(up, 3.14159265358979 / 2.0);
	AxisAngle<double> turnAngle = quarter.ToAxisAngle();
	VHAL_CHECK_NEAR(turnAngle.angle, 3.14159265358979 / 2.0, 1e-12);
	VHAL_CHECK_NEAR(turnAngle.axis.elements[2], 1.0, 1e-12);

	double angle = turnAngle.angle;
	double axisZ = turnAngle.axis.elements[2];
	VHAL_CHECK_NEAR(angle, 3.14159265358979 / 2.0, 1e-12);
	VHAL_CHECK_NEAR(axisZ, 1.0, 1e-12);

	Quaternion<double> identity;
	Quaternion<double> middle = Quaternion<double>::Slerp(identity, quarter, 0.5);
	VHAL_CHECK_NEAR(middle.z, std::sin(3.14159265358979 / 8.0), 1e-12);
	VHAL_CHECK_NEAR(middle.w, std::cos(3.14159265358979 / 8.0), 1e-12);

	Quaternion<double> turn = Quaternion<double>::FromAxisAngle(up, 3.14159265358979 / 2.0);
	ColumnVector<3, double> along;
	along.elements[0] = 1.0;
	ColumnVector<3, double> turned = turn.Rotate(along);
	VHAL_CHECK_NEAR(turned.elements[0], 0.0, 1e-12);
	VHAL_CHECK_NEAR(turned.elements[1], 1.0, 1e-12);
}


// Rotation.md: ToRotationMatrix, FromRotationMatrix, SO3Exp, SO3Log, and the round trip.
void ExampleRotation() {
	ColumnVector<3, double> up;
	up.elements[2] = 1.0;
	Quaternion<double> quarter = Quaternion<double>::FromAxisAngle(up, 3.14159265358979 / 2.0);
	Matrix<3, 3, double> rotation = ToRotationMatrix(quarter);
	VHAL_CHECK_NEAR(rotation(0, 1), -1.0, 1e-12);
	VHAL_CHECK_NEAR(rotation(1, 0), 1.0, 1e-12);

	Quaternion<double> recovered = FromRotationMatrix(rotation);
	VHAL_CHECK_NEAR(std::abs(recovered.Dot(quarter)), 1.0, 1e-12);

	ColumnVector<3, double> omega;
	omega.elements[2] = 3.14159265358979 / 2.0;
	Quaternion<double> fromVector = SO3Exp(omega);
	VHAL_CHECK_NEAR(fromVector.w, std::cos(3.14159265358979 / 4.0), 1e-12);
	VHAL_CHECK_NEAR(fromVector.z, std::sin(3.14159265358979 / 4.0), 1e-12);

	ColumnVector<3, double> back = SO3Log(fromVector);
	VHAL_CHECK_NEAR(back.elements[2], 3.14159265358979 / 2.0, 1e-12);

	ColumnVector<3, double> vector;
	vector.elements[0] = 0.3;
	vector.elements[1] = -0.5;
	vector.elements[2] = 0.2;
	ColumnVector<3, double> same = SO3Log(SO3Exp(vector));
	VHAL_CHECK_NEAR(same.elements[0], 0.3, 1e-12);
	VHAL_CHECK_NEAR(same.elements[1], -0.5, 1e-12);
	VHAL_CHECK_NEAR(same.elements[2], 0.2, 1e-12);
}


// Euler.md: the members, the round trip, and the gimbal lock.
void ExampleEuler() {
	EulerZyx<double> angles;
	angles.yaw = 0.5236;
	angles.pitch = -0.3491;
	angles.roll = 0.1745;

	Quaternion<double> attitude = FromEulerZyx(angles);
	EulerZyx<double> back = ToEulerZyx(attitude);
	VHAL_CHECK_NEAR(back.yaw, 0.5236, 1e-12);
	VHAL_CHECK_NEAR(back.pitch, -0.3491, 1e-12);
	VHAL_CHECK_NEAR(back.roll, 0.1745, 1e-12);

	Quaternion<double> fromAngles = FromEulerZyx(angles);
	VHAL_CHECK_NEAR(fromAngles.Norm(), 1.0, 1e-12);

	EulerZyx<double> lockAngles;
	lockAngles.yaw = 0.3;
	lockAngles.pitch = 1.5707963267948966;
	lockAngles.roll = 0.7;
	EulerZyx<double> locked = ToEulerZyx(FromEulerZyx(lockAngles));
	VHAL_CHECK_NEAR(locked.roll, 0.0, 1e-12);
	VHAL_CHECK_NEAR(locked.pitch, 1.5707963267948966, 1e-12);

	EulerZyx<float> start;
	start.yaw = 0.5f;
	start.pitch = -0.3f;
	start.roll = 0.2f;
	EulerZyx<float> round = ToEulerZyx(FromEulerZyx(start));
	VHAL_CHECK_NEAR(round.yaw, 0.5, 1e-5);
}


}


int main() {
	ExampleQuaternion();
	ExampleRotation();
	ExampleEuler();
	return VhalCheck::Finish("GeometryWikiExamples");
}
