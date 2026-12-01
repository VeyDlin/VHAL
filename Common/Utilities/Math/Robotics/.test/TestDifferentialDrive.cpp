#include <Utilities/Math/Robotics/Mobile/DifferentialDrive.h>
#include <VhalCheck.h>
#include <cmath>
#include <numbers>


// Host tests of the differential drive odometry: the midpoint and the exact arc integration, the straight line, and the refusal of a
// step length that is not positive. The wheel radius is r = 0.05 m and the track is b = 0.30 m. The wheel speeds and the heading are
// in turns (W4): a turn is 2 pi radians. The tests write the wheel speeds in radians per second as w / (2 pi) turns per second, so
// the numbers below read as radians: wR = 13 and wL = 7 rad/s give v = r (wR + wL) / 2 = 0.5 m/s and omega = r (wR - wL) / b = 1 rad/s.


namespace {


using Midpoint = Robotics::DifferentialDrive<+[] {
	return Robotics::DifferentialDriveBuilder<double>().WheelRadius(0.05).Track(0.30).Midpoint();
}>;


using Exact = Robotics::DifferentialDrive<+[] {
	return Robotics::DifferentialDriveBuilder<double>().WheelRadius(0.05).Track(0.30).ExactArc();
}>;


using ExactFloat = Robotics::DifferentialDrive<+[] {
	return Robotics::DifferentialDriveBuilder<float>().WheelRadius(0.05f).Track(0.30f).ExactArc();
}>;


// Converts radians to turns for the test inputs.
constexpr double TurnsOf(double radians) {
	return radians / (2.0 * std::numbers::pi);
}


// Derivation of the bounds (no run has been made when they are set).
//
// Straight line, omega = 0: the midpoint and the exact arc both give x += v dt cos(theta) and y += v dt sin(theta) with no
// approximation. The error is the rounding of a few operations on values of order 1 per step, so 10 steps stay below 1e-12.
//
// Exact arc, one step, double: the result is the closed form of the arc. Per step the rounding is a few double ulps of values of
// order 1, which is 1e-15 or less, so one step is checked to 1e-12.
//
// Exact arc, full circle, double: N = 100 steps of dt = 2 pi / 100 with omega = 1 rad/s and v = 0.5 m/s return to the origin with the
// heading one turn. The rounding of each step is at most 8 eps (eps = 2.2e-16) on values of order 1, so the accumulated rounding is at
// most 100 * 8 * 2.2e-16 = 1.8e-13. The heading error grows by at most ulp(2 pi) / 2 = 4.4e-16 per step, and its effect on the position
// is at most sum_k v dt (k ulp / 2) = v dt N^2 ulp / 4 = 0.5 * 0.0628 * 1e4 * 8.9e-16 / 4 ~ 7e-14. The total is below 2.5e-13, so the
// bound is 1e-12.
//
// Midpoint against exact arc, double, omega = 1 rad/s, v = 0.5 m/s, dt = 0.05 s, T = 5 s (N = 100): each midpoint step replaces the
// exact factor S(phi) = sin(phi) / phi of the step, with phi = omega dt / 2, by 1. The per-step error vector is v dt (1 - S(phi)) times
// the unit vector of the mid heading, and 0 <= 1 - sin(phi)/phi <= phi^2 / 6 for every phi. So each step's error is at most
// v dt (omega dt)^2 / 24. The heading is exact in both, so the error vectors add up to at most N v dt (omega dt)^2 / 24 =
// v T omega^2 dt^2 / 24. With v = 0.5, T = 5, omega = 1, dt = 0.05 that is 0.5 * 5 * 0.0025 / 24 = 2.604e-4.
//
// Refused step: a step length of zero or less is refused with invalidParameter, and the pose is kept.


void CheckStraightLine() {
	Midpoint midpoint;
	Exact exact;
	midpoint.Reset(Robotics::PlanarPose<double>{0.0, 0.0, 0.0});
	exact.Reset(Robotics::PlanarPose<double>{0.0, 0.0, 0.0});

	// wL = wR = 10 rad/s: v = 0.05 * 10 = 0.5 m/s, omega = 0.
	for (int step = 0; step < 10; ++step) {
		VHAL_CHECK(midpoint.Update(TurnsOf(10.0), TurnsOf(10.0), 0.1) == ResultStatus::ok);
		VHAL_CHECK(exact.Update(TurnsOf(10.0), TurnsOf(10.0), 0.1) == ResultStatus::ok);
	}

	VHAL_CHECK_NEAR(midpoint.Pose().x, 0.5, 1e-12);
	VHAL_CHECK_NEAR(midpoint.Pose().y, 0.0, 1e-12);
	VHAL_CHECK_NEAR(midpoint.Pose().theta, 0.0, 1e-12);
	VHAL_CHECK_NEAR(exact.Pose().x, 0.5, 1e-12);
	VHAL_CHECK_NEAR(exact.Pose().y, 0.0, 1e-12);
	VHAL_CHECK_NEAR(exact.Pose().theta, 0.0, 1e-12);
}


void CheckExactArcOneStep() {
	Exact exact;
	exact.Reset(Robotics::PlanarPose<double>{0.1, -0.2, TurnsOf(0.4)});

	// wL = 7, wR = 13 rad/s: v = 0.5 m/s, omega = 1 rad/s, step dt = 0.3 s. The closed form of the arc of radius R = v / omega = 0.5.
	VHAL_CHECK(exact.Update(TurnsOf(7.0), TurnsOf(13.0), 0.3) == ResultStatus::ok);

	const double radius = 0.5;
	const double endHeading = 0.4 + 0.3;
	VHAL_CHECK_NEAR(exact.Pose().x, 0.1 + radius * (std::sin(endHeading) - std::sin(0.4)), 1e-12);
	VHAL_CHECK_NEAR(exact.Pose().y, -0.2 - radius * (std::cos(endHeading) - std::cos(0.4)), 1e-12);
	VHAL_CHECK_NEAR(exact.Pose().theta, TurnsOf(endHeading), 1e-12);
}


void CheckExactArcFullCircle() {
	constexpr int steps = 100;
	const double dt = 2.0 * std::numbers::pi / steps;

	Exact exact;
	exact.Reset(Robotics::PlanarPose<double>{0.0, 0.0, 0.0});

	for (int step = 0; step < steps; ++step) {
		VHAL_CHECK(exact.Update(TurnsOf(7.0), TurnsOf(13.0), dt) == ResultStatus::ok);
	}

	VHAL_CHECK_NEAR(exact.Pose().x, 0.0, 1e-12);
	VHAL_CHECK_NEAR(exact.Pose().y, 0.0, 1e-12);
	VHAL_CHECK_NEAR(exact.Pose().theta, 1.0, 1e-12);
}


void CheckExactArcFloat() {
	ExactFloat exact;
	exact.Reset(Robotics::PlanarPose<float>{0.0f, 0.0f, 0.0f});

	// Float: the same full circle with 100 steps. The tolerance 1e-5 is a requirement of the float form, not a derivation: the float
	// rounding unit is 2^-24 (about 6e-8), and the test states the requirement as the tolerance of the float circle.
	const float dt = static_cast<float>(2.0 * std::numbers::pi / 100.0);
	for (int step = 0; step < 100; ++step) {
		VHAL_CHECK(exact.Update(static_cast<float>(TurnsOf(7.0)), static_cast<float>(TurnsOf(13.0)), dt) == ResultStatus::ok);
	}

	VHAL_CHECK_NEAR(exact.Pose().x, 0.0, 1e-5);
	VHAL_CHECK_NEAR(exact.Pose().y, 0.0, 1e-5);
}


void CheckMidpointAgainstExact() {
	Midpoint midpoint;
	Exact exact;

	for (int step = 0; step < 100; ++step) {
		VHAL_CHECK(midpoint.Update(TurnsOf(7.0), TurnsOf(13.0), 0.05) == ResultStatus::ok);
		VHAL_CHECK(exact.Update(TurnsOf(7.0), TurnsOf(13.0), 0.05) == ResultStatus::ok);
	}

	const double dx = midpoint.Pose().x - exact.Pose().x;
	const double dy = midpoint.Pose().y - exact.Pose().y;
	const double error = std::sqrt(dx * dx + dy * dy);

	// The derived bound v T omega^2 dt^2 / 24 with v = 0.5, T = 5, omega = 1, dt = 0.05.
	const double bound = 0.5 * 5.0 * 1.0 * 0.05 * 0.05 / 24.0;

	VHAL_CHECK(error <= bound);
	VHAL_CHECK_NEAR(midpoint.Pose().theta, exact.Pose().theta, 1e-12);
}


void CheckRefusedStep() {
	Exact exact;
	exact.Reset(Robotics::PlanarPose<double>{1.0, 2.0, 0.5});

	VHAL_CHECK(exact.Update(TurnsOf(7.0), TurnsOf(13.0), 0.0) == ResultStatus::invalidParameter);
	VHAL_CHECK(exact.Update(TurnsOf(7.0), TurnsOf(13.0), -0.1) == ResultStatus::invalidParameter);
	VHAL_CHECK_NEAR(exact.Pose().x, 1.0, 0.0);
	VHAL_CHECK_NEAR(exact.Pose().y, 2.0, 0.0);
	VHAL_CHECK_NEAR(exact.Pose().theta, 0.5, 0.0);
}


}


int main() {
	CheckStraightLine();
	CheckExactArcOneStep();
	CheckExactArcFullCircle();
	CheckExactArcFloat();
	CheckMidpointAgainstExact();
	CheckRefusedStep();

	return VhalCheck::Finish("TestDifferentialDrive");
}
