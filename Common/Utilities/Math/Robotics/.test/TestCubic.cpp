#include <Utilities/Math/Robotics/Spline/Cubic.h>
#include <VhalCheck.h>
#include <array>
#include <cmath>


// Host tests of the cubic spline: the interpolation at the knots, the reproduction of a cubic by the not-a-knot and the clamped
// splines, the end values of the natural spline, the continuity of the curvature, and the refusals of a fit.
//
// The reference is the cubic p(x) = x^3 - 2 x^2 + x + 1, with p' = 3 x^2 - 4 x + 1 and p'' = 6 x - 4. A not-a-knot spline and a
// clamped spline with the exact end slopes (p'(0) = 1 and p'(2) = 5) reproduce p exactly: the end conditions are the ones p satisfies.
// The solve of the test system has a diagonal margin, and its rounding is a few eps on values of order 10, so the reproduction is
// checked to 1e-12 for the value and the slope, and to 1e-11 for the curvature (the curvature is 6x - 4, of order 10). These are
// tolerances of the rounding of the exact reproduction, derived from the size of the entries.
//
// The curvature continuity across an interior knot of the sine spline is a requirement, not a derivation: the jump of S'' over a
// distance 2e-9 is 2e-9 times |S'''|, which is of order 1e-8 for this data, and the check is 1e-6.


namespace {


using NotAKnotSpline = Robotics::Spline::Cubic<+[] {
	return Robotics::Spline::CubicBuilder<double>().NotAKnot().Derivatives();
}, 8>;


using ClampedSpline = Robotics::Spline::Cubic<+[] {
	return Robotics::Spline::CubicBuilder<double>().Clamped(1.0, 5.0).Derivatives();
}, 8>;


using NaturalSpline = Robotics::Spline::Cubic<+[] {
	return Robotics::Spline::CubicBuilder<double>().Natural().Derivatives();
}, 8>;


double Cubic(double x) {
	return x * x * x - 2.0 * x * x + x + 1.0;
}


double CubicSlope(double x) {
	return 3.0 * x * x - 4.0 * x + 1.0;
}


double CubicCurvature(double x) {
	return 6.0 * x - 4.0;
}


constexpr std::array<Robotics::Point<double>, 5> CubicKnots() {
	return {
		Robotics::Point<double>{0.0, 1.0},
		Robotics::Point<double>{0.5, 1.125},
		Robotics::Point<double>{1.0, 1.0},
		Robotics::Point<double>{1.7, 1.833},
		Robotics::Point<double>{2.0, 3.0}};
}


void CheckNotAKnotReproducesCubic() {
	NotAKnotSpline spline;
	const std::array<Robotics::Point<double>, 5> knots = {
		Robotics::Point<double>{0.0, Cubic(0.0)},
		Robotics::Point<double>{0.5, Cubic(0.5)},
		Robotics::Point<double>{1.0, Cubic(1.0)},
		Robotics::Point<double>{1.7, Cubic(1.7)},
		Robotics::Point<double>{2.0, Cubic(2.0)}};
	VHAL_CHECK(spline.Fit(knots) == ResultStatus::ok);

	for (const Robotics::Point<double>& knot : knots) {
		VHAL_CHECK_NEAR(spline.Value(knot.x), knot.y, 1e-12);
	}

	const std::array<double, 4> samples = {0.25, 0.8, 1.4, 1.9};
	for (double x : samples) {
		VHAL_CHECK_NEAR(spline.Value(x), Cubic(x), 1e-12);
		VHAL_CHECK_NEAR(spline.Derivative(x), CubicSlope(x), 1e-12);
		VHAL_CHECK_NEAR(spline.Curvature(x), CubicCurvature(x), 1e-11);
	}
}


void CheckClampedReproducesCubic() {
	ClampedSpline spline;
	const std::array<Robotics::Point<double>, 5> knots = CubicKnots();
	VHAL_CHECK(spline.Fit(knots) == ResultStatus::ok);

	const std::array<double, 4> samples = {0.25, 0.8, 1.4, 1.9};
	for (double x : samples) {
		VHAL_CHECK_NEAR(spline.Value(x), Cubic(x), 1e-12);
		VHAL_CHECK_NEAR(spline.Derivative(x), CubicSlope(x), 1e-12);
	}

	// The first derivative at the ends is the clamp values.
	VHAL_CHECK_NEAR(spline.Derivative(0.0), 1.0, 1e-12);
	VHAL_CHECK_NEAR(spline.Derivative(2.0), 5.0, 1e-12);
}


void CheckNaturalEnds() {
	NaturalSpline spline;
	const std::array<Robotics::Point<double>, 6> knots = {
		Robotics::Point<double>{0.0, std::sin(0.0)},
		Robotics::Point<double>{0.5, std::sin(0.5)},
		Robotics::Point<double>{1.1, std::sin(1.1)},
		Robotics::Point<double>{1.8, std::sin(1.8)},
		Robotics::Point<double>{2.6, std::sin(2.6)},
		Robotics::Point<double>{3.0, std::sin(3.0)}};
	VHAL_CHECK(spline.Fit(knots) == ResultStatus::ok);

	for (const Robotics::Point<double>& knot : knots) {
		VHAL_CHECK_NEAR(spline.Value(knot.x), knot.y, 1e-12);
	}

	VHAL_CHECK_NEAR(spline.Curvature(0.0), 0.0, 1e-12);
	VHAL_CHECK_NEAR(spline.Curvature(3.0), 0.0, 1e-12);
}


void CheckCurvatureContinuity() {
	NaturalSpline spline;
	const std::array<Robotics::Point<double>, 6> knots = {
		Robotics::Point<double>{0.0, std::sin(0.0)},
		Robotics::Point<double>{0.5, std::sin(0.5)},
		Robotics::Point<double>{1.1, std::sin(1.1)},
		Robotics::Point<double>{1.8, std::sin(1.8)},
		Robotics::Point<double>{2.6, std::sin(2.6)},
		Robotics::Point<double>{3.0, std::sin(3.0)}};
	VHAL_CHECK(spline.Fit(knots) == ResultStatus::ok);

	const double delta = 1e-9;
	for (std::size_t index = 1; index + 1 < knots.size(); ++index) {
		const double x = knots[index].x;
		VHAL_CHECK(std::fabs(spline.Curvature(x - delta) - spline.Curvature(x + delta)) <= 1e-6);
		VHAL_CHECK(std::fabs(spline.Derivative(x - delta) - spline.Derivative(x + delta)) <= 1e-6);
	}
}


void CheckRefusedFits() {
	NotAKnotSpline spline;
	VHAL_CHECK(spline.Fit(CubicKnots()) == ResultStatus::ok);

	const std::array<Robotics::Point<double>, 3> fewKnots = {
		Robotics::Point<double>{0.0, 0.0},
		Robotics::Point<double>{1.0, 1.0},
		Robotics::Point<double>{2.0, 2.0}};
	VHAL_CHECK(spline.Fit(fewKnots) == ResultStatus::invalidParameter);

	const std::array<Robotics::Point<double>, 4> unsorted = {
		Robotics::Point<double>{0.0, 0.0},
		Robotics::Point<double>{2.0, 1.0},
		Robotics::Point<double>{1.0, 1.0},
		Robotics::Point<double>{3.0, 2.0}};
	VHAL_CHECK(spline.Fit(unsorted) == ResultStatus::invalidParameter);

	std::array<Robotics::Point<double>, 9> tooMany{};
	for (std::size_t index = 0; index < tooMany.size(); ++index) {
		tooMany[index] = Robotics::Point<double>{static_cast<double>(index), 0.0};
	}
	VHAL_CHECK(spline.Fit(tooMany) == ResultStatus::outOfRange);

	// The previous spline is kept: it still reproduces the cubic at 1.4.
	VHAL_CHECK_NEAR(spline.Value(1.4), Cubic(1.4), 1e-12);
}


}


int main() {
	CheckNotAKnotReproducesCubic();
	CheckClampedReproducesCubic();
	CheckNaturalEnds();
	CheckCurvatureContinuity();
	CheckRefusedFits();

	return VhalCheck::Finish("TestCubic");
}
