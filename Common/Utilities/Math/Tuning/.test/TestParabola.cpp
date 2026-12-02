#include <VHAL.h>
#include <Utilities/Math/Tuning/Extremum/Parabola.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <cmath>
#include <limits>


// Host tests of the parabolic vertex through three points. The method is the vertex formula of Brent (1973), Algorithms for Minimization
// without Derivatives, chapter 5, section 4, eqs. (4.3) to (4.5), as stated in the track's source notes: with N = (x1 - x0)^2 (f1 - f2)
// - (x1 - x2)^2 (f1 - f0) and D = (x1 - x0)(f1 - f2) - (x1 - x2)(f1 - f0), the vertex is x1 - N / (2 D).
//
// The objective of the float test is f(x) = (x - 0.3)^2 + 1 at x = 0, 0.5, 1, so f0 = 1.09, f1 = 1.04 and f2 = 1.49 (all in [1, 2)).
// The vertex is exactly 0.3. Bounds, derived before the run:
//   Sensitivities of the vertex to the three values, with a = x1 - x0 = 0.5 and c = x1 - x2 = -0.5, N = -0.1 and D = -0.25:
//     dx/df0 = 0.9, dx/df1 = -0.8, dx/df2 = -0.1; their absolute sum is 1.8.
//   Rounding of each input value to float is at most 2^-24 = 5.96e-8 (the values are in [1, 2)), so the inputs move the vertex by at
//   most 1.8 * 5.96e-8 = 1.07e-7.
//   The arithmetic (N, D and the quotient, each rounded once or twice) moves the vertex by at most about 5e-8.
//   The float constant 0.3 differs from 0.3 by at most 1.2e-8.
//   Total: 1.9e-7, and the test bound is 3e-7.
// The double test has the same sensitivities; its rounding is 2^-53 per operation, so the bound is 1e-14.
//
// The mirrored objective f(x) = -(x - 0.3)^2 has the same vertex and the same sensitivities (N and D both change sign, so the quotient
// does not), and its values are in [-1, 0], so the float bound holds with the same 3e-7.


namespace {


constexpr double peakAbscissa = 0.3;


// The convex objective is (x - 0.3)^2 + 1; the concave one is -(x - 0.3)^2.
template<std::floating_point RealType>
RealType Objective(double abscissa, bool convex) {
	const double offset = abscissa - peakAbscissa;
	const double value = convex ? offset * offset + 1.0 : -offset * offset;
	return static_cast<RealType>(value);
}


void CheckFloatExact() {
	const float x0 = 0.0f;
	const float x1 = 0.5f;
	const float x2 = 1.0f;
	const Tuning::ParabolicVertexResult<float> result = Tuning::ParabolicVertex<float>::Fit(
		x0, Objective<float>(0.0, true),
		x1, Objective<float>(0.5, true),
		x2, Objective<float>(1.0, true));
	VHAL_CHECK(result.status == ResultStatus::ok);
	VHAL_CHECK(std::fabs(static_cast<double>(result.vertex) - peakAbscissa) <= 3e-7);
}


void CheckDoubleExact() {
	const Tuning::ParabolicVertexResult<double> result = Tuning::ParabolicVertex<double>::Fit(
		0.0, Objective<double>(0.0, true),
		0.5, Objective<double>(0.5, true),
		1.0, Objective<double>(1.0, true));
	VHAL_CHECK(result.status == ResultStatus::ok);
	VHAL_CHECK(std::fabs(result.vertex - peakAbscissa) <= 1e-14);
}


// A concave parabola (a maximum) gives the same vertex with the same bound.
void CheckFloatConcave() {
	const Tuning::ParabolicVertexResult<float> result = Tuning::ParabolicVertex<float>::Fit(
		0.0f, Objective<float>(0.0, false),
		0.5f, Objective<float>(0.5, false),
		1.0f, Objective<float>(1.0, false));
	VHAL_CHECK(result.status == ResultStatus::ok);
	VHAL_CHECK(std::fabs(static_cast<double>(result.vertex) - peakAbscissa) <= 3e-7);
}


// Three values on one line have no curvature: the vertex is not formed, the status is invalidParameter, and the vertex is the middle
// abscissa (the caller keeps the best sampled point).
void CheckCollinear() {
	const Tuning::ParabolicVertexResult<float> result = Tuning::ParabolicVertex<float>::Fit(
		0.0f, 0.0f,
		0.5f, 0.5f,
		1.0f, 1.0f);
	VHAL_CHECK(result.status == ResultStatus::invalidParameter);
	VHAL_CHECK_NEAR(result.vertex, 0.5f, 0.0f);
}


void CheckUnordered() {
	const Tuning::ParabolicVertexResult<float> equal = Tuning::ParabolicVertex<float>::Fit(
		0.5f, 1.0f,
		0.5f, 0.0f,
		1.0f, 1.0f);
	VHAL_CHECK(equal.status == ResultStatus::invalidParameter);

	const Tuning::ParabolicVertexResult<float> reversed = Tuning::ParabolicVertex<float>::Fit(
		1.0f, 1.09f,
		0.5f, 1.04f,
		0.0f, 1.49f);
	VHAL_CHECK(reversed.status == ResultStatus::invalidParameter);
}


void CheckNonFinite() {
	const float nan = std::numeric_limits<float>::quiet_NaN();
	const float infinity = std::numeric_limits<float>::infinity();

	const Tuning::ParabolicVertexResult<float> nanValue = Tuning::ParabolicVertex<float>::Fit(
		0.0f, 1.09f,
		0.5f, nan,
		1.0f, 1.49f);
	VHAL_CHECK(nanValue.status == ResultStatus::invalidParameter);
	VHAL_CHECK_NEAR(nanValue.vertex, 0.5f, 0.0f);

	const Tuning::ParabolicVertexResult<float> infiniteAbscissa = Tuning::ParabolicVertex<float>::Fit(
		0.0f, 1.09f,
		0.5f, 1.04f,
		infinity, 1.49f);
	VHAL_CHECK(infiniteAbscissa.status == ResultStatus::invalidParameter);
}


}


int main() {
	CheckFloatExact();
	CheckDoubleExact();
	CheckFloatConcave();
	CheckCollinear();
	CheckUnordered();
	CheckNonFinite();
	return VhalCheck::Finish("TestParabola");
}
