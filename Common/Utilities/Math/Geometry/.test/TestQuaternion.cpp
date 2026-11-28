#include <Utilities/Math/Geometry/Quaternion.h>
#include <VhalCheck.h>
#include <cmath>
#include <numbers>


// Host tests of Quaternion: the product with the conjugate gives the identity, Normalized, the rotations of (1, 0, 0) by 90 and 180 degrees,
// the axis and angle of a turn and of the identity, and Slerp at its ends, at the midpoint, on the short arc and in the linear form.


namespace {


Quaternion<double> Make(double w, double x, double y, double z) {
	return Quaternion<double>{w, x, y, z};
}


template<typename T>
ColumnVector<3, T> Axis(T x, T y, T z) {
	ColumnVector<3, T> result;
	result.elements[0] = x;
	result.elements[1] = y;
	result.elements[2] = z;
	return result;
}


ColumnVector<3, double> Vector3(double x, double y, double z) {
	ColumnVector<3, double> result;
	result.elements[0] = x;
	result.elements[1] = y;
	result.elements[2] = z;
	return result;
}


void CheckConjugateProduct() {
	Quaternion<double> unit = Make(0.5, 0.5, 0.5, 0.5);
	Quaternion<double> identity = unit * unit.Conjugate();
	VHAL_CHECK_NEAR(identity.w, 1.0, 1e-12);
	VHAL_CHECK_NEAR(identity.x, 0.0, 1e-12);
	VHAL_CHECK_NEAR(identity.y, 0.0, 1e-12);
	VHAL_CHECK_NEAR(identity.z, 0.0, 1e-12);
}


void CheckNormalized() {
	Quaternion<double> scaled = Make(2.0, 0.0, 0.0, 0.0);
	Quaternion<double> unit = scaled.Normalized();
	VHAL_CHECK_NEAR(unit.w, 1.0, 1e-12);
	VHAL_CHECK_NEAR(unit.x, 0.0, 1e-12);

	Quaternion<double> zero = Make(0.0, 0.0, 0.0, 0.0);
	Quaternion<double> fallback = zero.Normalized();
	VHAL_CHECK_NEAR(fallback.w, 1.0, 1e-12);
}


// The product is the composition: a 90 degree turn about z followed by another is the 180 degree turn, which takes (1, 0, 0) to (-1, 0, 0).
void CheckProductComposes() {
	Quaternion<double> quarter = Quaternion<double>::FromAxisAngle(Vector3(0.0, 0.0, 1.0), std::numbers::pi / 2.0);
	Quaternion<double> half = quarter * quarter;
	ColumnVector<3, double> turned = half.Rotate(Vector3(1.0, 0.0, 0.0));
	VHAL_CHECK_NEAR(turned.elements[0], -1.0, 1e-12);
	VHAL_CHECK_NEAR(turned.elements[1], 0.0, 1e-12);
	VHAL_CHECK_NEAR(turned.elements[2], 0.0, 1e-12);
}


// (1, 0, 0) turned by 90 degrees about z is (0, 1, 0). The quaternion of that turn is (cos 45, 0, 0, sin 45).
void CheckRotations() {
	Quaternion<double> quarter = Make(std::cos(std::numbers::pi / 4.0), 0.0, 0.0, std::sin(std::numbers::pi / 4.0));
	ColumnVector<3, double> onZ = quarter.Rotate(Vector3(1.0, 0.0, 0.0));
	VHAL_CHECK_NEAR(onZ.elements[0], 0.0, 1e-12);
	VHAL_CHECK_NEAR(onZ.elements[1], 1.0, 1e-12);
	VHAL_CHECK_NEAR(onZ.elements[2], 0.0, 1e-12);

	// A 180 degree turn about x leaves a vector along x unchanged and reverses one along y.
	Quaternion<double> half = Make(0.0, 1.0, 0.0, 0.0);
	ColumnVector<3, double> alongX = half.Rotate(Vector3(1.0, 0.0, 0.0));
	VHAL_CHECK_NEAR(alongX.elements[0], 1.0, 1e-12);
	ColumnVector<3, double> alongY = half.Rotate(Vector3(0.0, 1.0, 0.0));
	VHAL_CHECK_NEAR(alongY.elements[1], -1.0, 1e-12);
	VHAL_CHECK_NEAR(alongY.elements[0], 0.0, 1e-12);
}


// The axis (0, 3, 4) / 5 and the angle 0.6 are recovered from the quaternion of the turn.
void CheckAxisAngle() {
	Quaternion<double> turn = Quaternion<double>::FromAxisAngle(Vector3(0.0, 3.0, 4.0), 0.6);
	VHAL_CHECK_NEAR(turn.Norm(), 1.0, 1e-12);

	AxisAngle<double> recovered = turn.ToAxisAngle();
	VHAL_CHECK_NEAR(recovered.angle, 0.6, 1e-12);
	VHAL_CHECK_NEAR(recovered.axis.elements[1], 0.6, 1e-12);
	VHAL_CHECK_NEAR(recovered.axis.elements[2], 0.8, 1e-12);

	// A zero axis is the identity, and the identity has a zero angle.
	Quaternion<double> none = Quaternion<double>::FromAxisAngle(Vector3(0.0, 0.0, 0.0), 1.0);
	VHAL_CHECK_NEAR(none.w, 1.0, 1e-12);
	AxisAngle<double> identity = none.ToAxisAngle();
	VHAL_CHECK_NEAR(identity.angle, 0.0, 1e-12);
	VHAL_CHECK_NEAR(identity.axis.elements[2], 0.0, 1e-12);
}


// The quaternion -q is the same rotation: the axis-angle form takes the short arc, so the angle is the one of q, in [0, pi].
void CheckShortArcInAxisAngle() {
	Quaternion<double> turn = Quaternion<double>::FromAxisAngle(Vector3(1.0, 0.0, 0.0), 1.0);
	Quaternion<double> negated = Make(-turn.w, -turn.x, -turn.y, -turn.z);
	AxisAngle<double> recovered = negated.ToAxisAngle();
	VHAL_CHECK_NEAR(recovered.angle, 1.0, 1e-12);
	VHAL_CHECK_NEAR(recovered.axis.elements[0], 1.0, 1e-12);
}


void CheckSlerpEnds() {
	Quaternion<double> from = Quaternion<double>::FromAxisAngle(Vector3(0.0, 0.0, 1.0), 0.3);
	Quaternion<double> to = Quaternion<double>::FromAxisAngle(Vector3(0.0, 0.0, 1.0), 1.1);

	Quaternion<double> start = Quaternion<double>::Slerp(from, to, 0.0);
	VHAL_CHECK_NEAR(start.w, from.w, 1e-12);
	VHAL_CHECK_NEAR(start.z, from.z, 1e-12);

	Quaternion<double> end = Quaternion<double>::Slerp(from, to, 1.0);
	VHAL_CHECK_NEAR(end.w, to.w, 1e-12);
	VHAL_CHECK_NEAR(end.z, to.z, 1e-12);
}


// The midpoint of the identity and a 90 degree turn about z is the 45 degree turn about z.
void CheckSlerpMidpoint() {
	Quaternion<double> identity = Make(1.0, 0.0, 0.0, 0.0);
	Quaternion<double> quarter = Quaternion<double>::FromAxisAngle(Vector3(0.0, 0.0, 1.0), std::numbers::pi / 2.0);
	Quaternion<double> middle = Quaternion<double>::Slerp(identity, quarter, 0.5);
	Quaternion<double> expected = Quaternion<double>::FromAxisAngle(Vector3(0.0, 0.0, 1.0), std::numbers::pi / 4.0);
	VHAL_CHECK_NEAR(middle.w, expected.w, 1e-12);
	VHAL_CHECK_NEAR(middle.z, expected.z, 1e-12);
}


// The target with a negative dot product is the same rotation as its negation, so the interpolation takes the short arc: the
// midpoint of the identity and -q, where q is the 90 degree turn, is the 45 degree turn, not the 315 degree one.
void CheckSlerpShortArc() {
	Quaternion<double> identity = Make(1.0, 0.0, 0.0, 0.0);
	Quaternion<double> quarter = Quaternion<double>::FromAxisAngle(Vector3(0.0, 0.0, 1.0), std::numbers::pi / 2.0);
	Quaternion<double> negated = Make(-quarter.w, -quarter.x, -quarter.y, -quarter.z);
	Quaternion<double> middle = Quaternion<double>::Slerp(identity, negated, 0.5);
	Quaternion<double> expected = Quaternion<double>::FromAxisAngle(Vector3(0.0, 0.0, 1.0), std::numbers::pi / 4.0);
	VHAL_CHECK_NEAR(middle.w, expected.w, 1e-12);
	VHAL_CHECK_NEAR(middle.z, expected.z, 1e-12);
}


// Two quaternions 1e-4 apart use the linear form, which is normalized: the result is a unit quaternion between the two.
void CheckSlerpNearlyEqual() {
	Quaternion<double> from = Make(1.0, 0.0, 0.0, 0.0);
	Quaternion<double> to = Make(1.0, 1e-4, 0.0, 0.0).Normalized();
	Quaternion<double> middle = Quaternion<double>::Slerp(from, to, 0.5);
	VHAL_CHECK_NEAR(middle.Norm(), 1.0, 1e-12);
	VHAL_CHECK(middle.x > 0.0);
	VHAL_CHECK(middle.x < to.x);
}


// The components of 1e-23 have squares that underflow in float, and the components of 1e-160 have subnormal squares in double. The
// unit quaternion keeps the direction, and the norm of the result is one.
void CheckNormalizedTiny() {
	Quaternion<float> tinyFloat{0.0f, 1e-23f, 0.0f, 0.0f};
	Quaternion<float> unitFloat = tinyFloat.Normalized();
	VHAL_CHECK_NEAR(unitFloat.w, 0.0, 1e-7);
	VHAL_CHECK_NEAR(unitFloat.x, 1.0, 1e-6);
	VHAL_CHECK_NEAR(unitFloat.y, 0.0, 1e-7);
	VHAL_CHECK_NEAR(unitFloat.z, 0.0, 1e-7);

	Quaternion<double> tinyDouble = Make(0.0, 0.0, 1e-160, 0.0);
	Quaternion<double> unitDouble = tinyDouble.Normalized();
	VHAL_CHECK_NEAR(unitDouble.Norm(), 1.0, 1e-12);
	VHAL_CHECK_NEAR(unitDouble.y, 1.0, 1e-12);
}


// The axis and angle of a tiny vector part: the angle is twice the vector length, about the axis of that part.
void CheckAxisAngleTiny() {
	Quaternion<float> tinyFloat{1.0f, 1e-23f, 0.0f, 0.0f};
	AxisAngle<float> recoveredFloat = tinyFloat.ToAxisAngle();
	VHAL_CHECK_NEAR(static_cast<double>(recoveredFloat.angle) / 2e-23, 1.0, 1e-6);
	VHAL_CHECK_NEAR(recoveredFloat.axis.elements[0], 1.0, 1e-6);

	Quaternion<double> tinyDouble = Make(1.0, 0.0, 0.0, 1e-160);
	AxisAngle<double> recoveredDouble = tinyDouble.ToAxisAngle();
	VHAL_CHECK_NEAR(recoveredDouble.angle / 2e-160, 1.0, 1e-12);
	VHAL_CHECK_NEAR(recoveredDouble.axis.elements[2], 1.0, 1e-12);
}


// The norm of components of 1e-23 in float and 1e-160 in double: their squares underflow, so the norm is scaled by the largest
// component. The norm of the pair (1e-23, 1e-23) is sqrt(2) times 1e-23.
void CheckNormTiny() {
	Quaternion<float> tinyFloat{0.0f, 1e-23f, 0.0f, 0.0f};
	VHAL_CHECK_NEAR(static_cast<double>(tinyFloat.Norm()) / 1e-23, 1.0, 1e-6);

	Quaternion<float> tinyPair{0.0f, 1e-23f, 1e-23f, 0.0f};
	VHAL_CHECK_NEAR(static_cast<double>(tinyPair.Norm()) / 1e-23, std::sqrt(2.0), 1e-6);

	Quaternion<double> tinyDouble = Make(0.0, 0.0, 1e-160, 0.0);
	VHAL_CHECK_NEAR(tinyDouble.Norm() / 1e-160, 1.0, 1e-12);
}


// The turn about an axis of 1e-23 in float or 1e-160 in double: the axis has the same direction as its unit vector, so the turn is
// the one by 1.0 radian about that direction, with the half angle 0.5.
void CheckFromAxisAngleTiny() {
	Quaternion<float> turnFloat = Quaternion<float>::FromAxisAngle(Axis<float>(1e-23f, 0.0f, 0.0f), 1.0f);
	VHAL_CHECK_NEAR(static_cast<double>(turnFloat.w), std::cos(0.5), 1e-6);
	VHAL_CHECK_NEAR(static_cast<double>(turnFloat.x), std::sin(0.5), 1e-6);
	VHAL_CHECK_NEAR(static_cast<double>(turnFloat.y), 0.0, 1e-7);

	Quaternion<double> turnDouble = Quaternion<double>::FromAxisAngle(Axis<double>(0.0, 0.0, 1e-160), 1.0);
	VHAL_CHECK_NEAR(turnDouble.w, std::cos(0.5), 1e-12);
	VHAL_CHECK_NEAR(turnDouble.z, std::sin(0.5), 1e-12);
}


}


int main() {
	CheckConjugateProduct();
	CheckNormalized();
	CheckNormalizedTiny();
	CheckAxisAngleTiny();
	CheckNormTiny();
	CheckFromAxisAngleTiny();
	CheckProductComposes();
	CheckRotations();
	CheckAxisAngle();
	CheckShortArcInAxisAngle();
	CheckSlerpEnds();
	CheckSlerpMidpoint();
	CheckSlerpShortArc();
	CheckSlerpNearlyEqual();
	return VhalCheck::Finish("Quaternion");
}
