// Largest cubic spline, Cortex-M0+ (no FPU, the float forms in software): clamped ends with the derivatives, four knots, the value and the slope read.
#include <Utilities/Math/Robotics/Spline/Cubic.h>


using Trajectory = Robotics::Spline::Cubic<+[] {
	return Robotics::Spline::CubicBuilder<float>().Clamped(0.0f, 0.0f).Derivatives();
}, 64>;


float SizeRun(float target, float dt) {
	Trajectory curve;
	Robotics::PlanePoint<float> knots[4] = {
		Robotics::PlanePoint<float>{0.0f, 0.0f},
		Robotics::PlanePoint<float>{1.0f, target},
		Robotics::PlanePoint<float>{2.0f, dt},
		Robotics::PlanePoint<float>{3.0f, 1.0f}};
	curve.Fit(knots);
	return curve.Value(1.5f) + curve.Derivative(1.5f);
}
