#include <Utilities/Math/Robotics/Spline/Cubic.h>
#include <VhalCheck.h>
#include <array>
#include <cmath>
#include <limits>


// Host tests of the cubic spline: the interpolation at the knots, the reproduction of a cubic by the not-a-knot and the clamped
// splines, the end values of the natural spline, the continuity of the curvature, the minimum knots of each end condition (two for
// Natural and Clamped, four for NotAKnot) with the refusal below each, and the refusals of a fit.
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


using TwoKnotClampedSpline = Robotics::Spline::Cubic<+[] {
	return Robotics::Spline::CubicBuilder<double>().Clamped(0.0, 5.0).Derivatives();
}, 8>;


using NaturalFloatSpline = Robotics::Spline::Cubic<+[] {
	return Robotics::Spline::CubicBuilder<float>().Natural().Derivatives();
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


constexpr std::array<Robotics::PlanePoint<double>, 5> CubicKnots() {
	return {
		Robotics::PlanePoint<double>{0.0, 1.0},
		Robotics::PlanePoint<double>{0.5, 1.125},
		Robotics::PlanePoint<double>{1.0, 1.0},
		Robotics::PlanePoint<double>{1.7, 1.833},
		Robotics::PlanePoint<double>{2.0, 3.0}};
}


void CheckNotAKnotReproducesCubic() {
	NotAKnotSpline spline;
	const std::array<Robotics::PlanePoint<double>, 5> knots = {
		Robotics::PlanePoint<double>{0.0, Cubic(0.0)},
		Robotics::PlanePoint<double>{0.5, Cubic(0.5)},
		Robotics::PlanePoint<double>{1.0, Cubic(1.0)},
		Robotics::PlanePoint<double>{1.7, Cubic(1.7)},
		Robotics::PlanePoint<double>{2.0, Cubic(2.0)}};
	VHAL_CHECK(spline.Fit(knots) == ResultStatus::ok);

	for (const Robotics::PlanePoint<double>& knot : knots) {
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
	const std::array<Robotics::PlanePoint<double>, 5> knots = CubicKnots();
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
	const std::array<Robotics::PlanePoint<double>, 6> knots = {
		Robotics::PlanePoint<double>{0.0, std::sin(0.0)},
		Robotics::PlanePoint<double>{0.5, std::sin(0.5)},
		Robotics::PlanePoint<double>{1.1, std::sin(1.1)},
		Robotics::PlanePoint<double>{1.8, std::sin(1.8)},
		Robotics::PlanePoint<double>{2.6, std::sin(2.6)},
		Robotics::PlanePoint<double>{3.0, std::sin(3.0)}};
	VHAL_CHECK(spline.Fit(knots) == ResultStatus::ok);

	for (const Robotics::PlanePoint<double>& knot : knots) {
		VHAL_CHECK_NEAR(spline.Value(knot.x), knot.y, 1e-12);
	}

	VHAL_CHECK_NEAR(spline.Curvature(0.0), 0.0, 1e-12);
	VHAL_CHECK_NEAR(spline.Curvature(3.0), 0.0, 1e-12);
}


void CheckCurvatureContinuity() {
	NaturalSpline spline;
	const std::array<Robotics::PlanePoint<double>, 6> knots = {
		Robotics::PlanePoint<double>{0.0, std::sin(0.0)},
		Robotics::PlanePoint<double>{0.5, std::sin(0.5)},
		Robotics::PlanePoint<double>{1.1, std::sin(1.1)},
		Robotics::PlanePoint<double>{1.8, std::sin(1.8)},
		Robotics::PlanePoint<double>{2.6, std::sin(2.6)},
		Robotics::PlanePoint<double>{3.0, std::sin(3.0)}};
	VHAL_CHECK(spline.Fit(knots) == ResultStatus::ok);

	const double delta = 1e-9;
	for (std::size_t index = 1; index + 1 < knots.size(); ++index) {
		const double x = knots[index].x;
		VHAL_CHECK(std::fabs(spline.Curvature(x - delta) - spline.Curvature(x + delta)) <= 1e-6);
		VHAL_CHECK(std::fabs(spline.Derivative(x - delta) - spline.Derivative(x + delta)) <= 1e-6);
	}
}


// Two knots, Natural: there is no interior unknown and both second derivatives are 0, so the spline is the line through the knots,
// S(x) = 1 + 2 x on [0, 2]. The value at 1 is 3, the slope 2, the curvature 0 (exact, no rounding beyond the slope's).
void CheckTwoKnotNaturalIsLine() {
	NaturalSpline spline;
	const std::array<Robotics::PlanePoint<double>, 2> knots = {
		Robotics::PlanePoint<double>{0.0, 1.0},
		Robotics::PlanePoint<double>{2.0, 5.0}};
	VHAL_CHECK(spline.Fit(knots) == ResultStatus::ok);

	VHAL_CHECK_NEAR(spline.Value(1.0), 3.0, 1e-12);
	VHAL_CHECK_NEAR(spline.Derivative(1.0), 2.0, 1e-12);
	VHAL_CHECK_NEAR(spline.Curvature(1.0), 0.0, 1e-12);
}


// Two knots, Clamped: one cubic with the values and the slopes at both ends. The knots are the values of p at 1 and 2 (p(1) = 1,
// p(2) = 3) and the clamps are the exact slopes (p'(1) = 0 and p'(2) = 5). p is the cubic that matches these four data, so the spline
// is p. The two end equations are 2 sigma_0 + sigma_1 = 6 (Delta - d0) / h and sigma_0 + 2 sigma_1 = 6 (d1 - Delta) / h, with h = 1 and
// Delta = (3 - 1) / 1 = 2: the left right-hand side is 6 (2 - 0) / 1 = 12 and the right one is 6 (5 - 2) / 1 = 18, so sigma_0 =
// (2 * 12 - 18) / 3 = 2 = p''(1) and sigma_1 = (2 * 18 - 12) / 3 = 8 = p''(2). Both right-hand sides are nonzero, so a sign error in
// either of the two solved values is caught. Every number is exact in double, so the reproduction is to the same tolerances as the
// four-knot case.
void CheckTwoKnotClampedReproducesCubic() {
	TwoKnotClampedSpline spline;
	const std::array<Robotics::PlanePoint<double>, 2> knots = {
		Robotics::PlanePoint<double>{1.0, Cubic(1.0)},
		Robotics::PlanePoint<double>{2.0, Cubic(2.0)}};
	VHAL_CHECK(spline.Fit(knots) == ResultStatus::ok);

	const std::array<double, 4> samples = {0.25, 0.8, 1.4, 1.9};
	for (double x : samples) {
		VHAL_CHECK_NEAR(spline.Value(x), Cubic(x), 1e-12);
		VHAL_CHECK_NEAR(spline.Derivative(x), CubicSlope(x), 1e-12);
		VHAL_CHECK_NEAR(spline.Curvature(x), CubicCurvature(x), 1e-11);
	}
}


// Four knots, NotAKnot: the third derivative is continuous at the second and the penultimate knot, so with four knots the two
// intervals are one cubic. That cubic passes through the four samples of p, and p is the only cubic through them: the spline is p.
void CheckFourKnotNotAKnotReproducesCubic() {
	NotAKnotSpline spline;
	const std::array<Robotics::PlanePoint<double>, 4> knots = {
		Robotics::PlanePoint<double>{0.0, Cubic(0.0)},
		Robotics::PlanePoint<double>{0.5, Cubic(0.5)},
		Robotics::PlanePoint<double>{1.5, Cubic(1.5)},
		Robotics::PlanePoint<double>{2.0, Cubic(2.0)}};
	VHAL_CHECK(spline.Fit(knots) == ResultStatus::ok);

	const std::array<double, 4> samples = {0.25, 0.8, 1.4, 1.9};
	for (double x : samples) {
		VHAL_CHECK_NEAR(spline.Value(x), Cubic(x), 1e-12);
		VHAL_CHECK_NEAR(spline.Derivative(x), CubicSlope(x), 1e-12);
		VHAL_CHECK_NEAR(spline.Curvature(x), CubicCurvature(x), 1e-11);
	}
}


// Below the minimum of each condition: one knot is refused for Natural and Clamped (the two knots are their minimum, so one is below
// it), and three knots for NotAKnot in CheckRefusedFits.
void CheckRefusedBelowMinimum() {
	const std::array<Robotics::PlanePoint<double>, 1> oneKnot = {
		Robotics::PlanePoint<double>{0.0, 0.0}};

	NaturalSpline natural;
	VHAL_CHECK(natural.Fit(oneKnot) == ResultStatus::invalidParameter);

	ClampedSpline clamped;
	VHAL_CHECK(clamped.Fit(oneKnot) == ResultStatus::invalidParameter);
}


void CheckRefusedFits() {
	NotAKnotSpline spline;
	VHAL_CHECK(spline.Fit(CubicKnots()) == ResultStatus::ok);

	const std::array<Robotics::PlanePoint<double>, 3> fewKnots = {
		Robotics::PlanePoint<double>{0.0, 0.0},
		Robotics::PlanePoint<double>{1.0, 1.0},
		Robotics::PlanePoint<double>{2.0, 2.0}};
	VHAL_CHECK(spline.Fit(fewKnots) == ResultStatus::invalidParameter);

	const std::array<Robotics::PlanePoint<double>, 4> unsorted = {
		Robotics::PlanePoint<double>{0.0, 0.0},
		Robotics::PlanePoint<double>{2.0, 1.0},
		Robotics::PlanePoint<double>{1.0, 1.0},
		Robotics::PlanePoint<double>{3.0, 2.0}};
	VHAL_CHECK(spline.Fit(unsorted) == ResultStatus::invalidParameter);

	std::array<Robotics::PlanePoint<double>, 9> tooMany{};
	for (std::size_t index = 0; index < tooMany.size(); ++index) {
		tooMany[index] = Robotics::PlanePoint<double>{static_cast<double>(index), 0.0};
	}
	VHAL_CHECK(spline.Fit(tooMany) == ResultStatus::outOfRange);

	// The previous spline is kept: it still reproduces the cubic at 1.4.
	VHAL_CHECK_NEAR(spline.Value(1.4), Cubic(1.4), 1e-12);
}


// A NaN or an infinite value is refused with invalidParameter, in y and in x, and so is a spacing that overflows (the difference of two
// finite knots is infinite in float). The previous spline is kept: its value at 1.4 is the same as before the refusals.
void CheckRefusedNonFinite() {
	NaturalSpline spline;
	VHAL_CHECK(spline.Fit(CubicKnots()) == ResultStatus::ok);
	const double before = spline.Value(1.4);

	const double nan = std::numeric_limits<double>::quiet_NaN();
	const double infinity = std::numeric_limits<double>::infinity();

	const std::array<Robotics::PlanePoint<double>, 4> nanY = {
		Robotics::PlanePoint<double>{0.0, 0.0},
		Robotics::PlanePoint<double>{1.0, 1.0},
		Robotics::PlanePoint<double>{2.0, nan},
		Robotics::PlanePoint<double>{3.0, 3.0}};
	VHAL_CHECK(spline.Fit(nanY) == ResultStatus::invalidParameter);

	const std::array<Robotics::PlanePoint<double>, 4> infiniteY = {
		Robotics::PlanePoint<double>{0.0, 0.0},
		Robotics::PlanePoint<double>{1.0, 1.0},
		Robotics::PlanePoint<double>{2.0, infinity},
		Robotics::PlanePoint<double>{3.0, 3.0}};
	VHAL_CHECK(spline.Fit(infiniteY) == ResultStatus::invalidParameter);

	const std::array<Robotics::PlanePoint<double>, 4> nanX = {
		Robotics::PlanePoint<double>{0.0, 0.0},
		Robotics::PlanePoint<double>{1.0, 1.0},
		Robotics::PlanePoint<double>{nan, 2.0},
		Robotics::PlanePoint<double>{3.0, 3.0}};
	VHAL_CHECK(spline.Fit(nanX) == ResultStatus::invalidParameter);

	const std::array<Robotics::PlanePoint<float>, 2> overflowSpacing = {
		Robotics::PlanePoint<float>{-3.0e38f, 0.0f},
		Robotics::PlanePoint<float>{3.0e38f, 1.0f}};
	NaturalFloatSpline floatSpline;
	VHAL_CHECK(floatSpline.Fit(overflowSpacing) == ResultStatus::invalidParameter);

	VHAL_CHECK_NEAR(spline.Value(1.4), before, 1e-15);
}


}


int main() {
	CheckNotAKnotReproducesCubic();
	CheckFourKnotNotAKnotReproducesCubic();
	CheckClampedReproducesCubic();
	CheckTwoKnotClampedReproducesCubic();
	CheckNaturalEnds();
	CheckTwoKnotNaturalIsLine();
	CheckCurvatureContinuity();
	CheckRefusedFits();
	CheckRefusedNonFinite();
	CheckRefusedBelowMinimum();

	return VhalCheck::Finish("TestCubic");
}
