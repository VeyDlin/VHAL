// Smallest cubic spline, Cortex-M0+ (no FPU, the float forms in software): not-a-knot, four knots, one value read.
#include <Utilities/Math/Robotics/Spline/Cubic.h>


using Trajectory = Robotics::Spline::Cubic<+[] {
	return Robotics::Spline::CubicBuilder<float>().NotAKnot();
}, 8>;


float SizeRun(float target, float dt) {
	Trajectory curve;
	Robotics::Point<float> knots[4] = {
		Robotics::Point<float>{0.0f, 0.0f},
		Robotics::Point<float>{1.0f, target},
		Robotics::Point<float>{2.0f, dt},
		Robotics::Point<float>{3.0f, 1.0f}};
	curve.Fit(knots);
	return curve.Value(1.5f);
}
