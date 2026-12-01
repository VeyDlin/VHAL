#include <Utilities/Math/Robotics/Spline/Quintic.h>
#include <VhalCheck.h>
#include <cmath>


// Host tests of the point-to-point quintic segment: the boundary values at both ends, the velocity and the acceleration against the
// finite differences of the position and the velocity, the refusal of a duration that is not positive (the previous plan is kept), and
// the clamp of the time to the segment.
//
// Derived bounds (set before the run). The test plan is x0 = 0, x1 = 1, v0 = v1 = a0 = a1 = 0, T = 2. Its coefficients are
// c3 = 1.25, c4 = -0.9375, c5 = 0.1875, so x'''(t) = 7.5 - 22.5 t + 11.25 t^2 and x''''(t) = -22.5 + 22.5 t. On [0, 2] the largest
// |x'''| is 7.5 and the largest |x''''| is 22.5. The central difference of the position has the error h^2 M3 / 6 (truncation) plus
// eps max|x| / h (rounding, with max|x| about 1). With h = 1e-4 this is 1.25e-8 + 2.2e-12, so the velocity is checked to 1.26e-8. The
// central difference of the velocity has the error h^2 M4 / 6 with M4 = 22.5, plus eps max|v| / h with max|v| about 0.94: 3.75e-8 +
// 2e-12, so the acceleration is checked to 3.8e-8. The evaluation points are 0.5, 1.0 and 1.5, so t +- h stays inside [0, 2].
//
// Boundary values: Horner's form sums terms of size |c_k| T^k, which are at most about 10 for the test plan below, so the rounding of
// an end value is about 10 eps = 2.2e-15, and the check is 1e-12.


namespace {


using Segment = Robotics::Spline::QuinticSegment<double>;
using State = Robotics::Spline::BoundaryState<double>;


void CheckBoundaryValues() {
	Segment segment;
	const State start{0.3, -0.5, 0.2};
	const State end{1.7, 0.4, -0.6};
	VHAL_CHECK(segment.Plan(start, end, 2.0) == ResultStatus::ok);

	const Motion::ProfileState<double> atStart = segment.At(0.0);
	VHAL_CHECK_NEAR(atStart.position, 0.3, 1e-12);
	VHAL_CHECK_NEAR(atStart.velocity, -0.5, 1e-12);
	VHAL_CHECK_NEAR(atStart.acceleration, 0.2, 1e-12);

	const Motion::ProfileState<double> atEnd = segment.At(2.0);
	VHAL_CHECK_NEAR(atEnd.position, 1.7, 1e-12);
	VHAL_CHECK_NEAR(atEnd.velocity, 0.4, 1e-12);
	VHAL_CHECK_NEAR(atEnd.acceleration, -0.6, 1e-12);
}


void CheckDerivativesByDifference() {
	Segment segment;
	VHAL_CHECK(segment.Plan(State{0.0, 0.0, 0.0}, State{1.0, 0.0, 0.0}, 2.0) == ResultStatus::ok);

	const double h = 1e-4;
	const double points[3] = {0.5, 1.0, 1.5};
	for (double t : points) {
		const Motion::ProfileState<double> before = segment.At(t - h);
		const Motion::ProfileState<double> middle = segment.At(t);
		const Motion::ProfileState<double> after = segment.At(t + h);

		const double velocityByDifference = (after.position - before.position) / (2.0 * h);
		VHAL_CHECK(std::fabs(middle.velocity - velocityByDifference) <= 1.26e-8);

		const double accelerationByDifference = (after.velocity - before.velocity) / (2.0 * h);
		VHAL_CHECK(std::fabs(middle.acceleration - accelerationByDifference) <= 3.8e-8);
	}
}


void CheckRefusedDuration() {
	Segment segment;
	VHAL_CHECK(segment.Plan(State{0.0, 0.0, 0.0}, State{1.0, 0.0, 0.0}, 2.0) == ResultStatus::ok);

	VHAL_CHECK(segment.Plan(State{5.0, 5.0, 5.0}, State{9.0, 9.0, 9.0}, 0.0) == ResultStatus::invalidParameter);
	VHAL_CHECK(segment.Plan(State{5.0, 5.0, 5.0}, State{9.0, 9.0, 9.0}, -1.0) == ResultStatus::invalidParameter);

	// The previous plan is kept: its end is at 1.
	VHAL_CHECK_NEAR(segment.At(2.0).position, 1.0, 1e-12);
	VHAL_CHECK_NEAR(segment.At(0.0).position, 0.0, 1e-12);
}


void CheckClampedTime() {
	Segment segment;
	const State start{0.3, -0.5, 0.2};
	const State end{1.7, 0.4, -0.6};
	VHAL_CHECK(segment.Plan(start, end, 2.0) == ResultStatus::ok);

	// A time before the start is the start, and a time after the end is the end: the polynomial is not extrapolated.
	VHAL_CHECK_NEAR(segment.At(-1.0).position, 0.3, 1e-12);
	VHAL_CHECK_NEAR(segment.At(5.0).position, 1.7, 1e-12);
	VHAL_CHECK_NEAR(segment.At(5.0).velocity, 0.4, 1e-12);
}


}


int main() {
	CheckBoundaryValues();
	CheckDerivativesByDifference();
	CheckRefusedDuration();
	CheckClampedTime();

	return VhalCheck::Finish("TestQuinticSegment");
}
