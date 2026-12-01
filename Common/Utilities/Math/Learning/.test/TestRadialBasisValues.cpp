#include <VHAL.h>
#include <Utilities/Math/Learning/RadialBasisNetwork.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>


// Host tests of the basis functions and the output of the radial-basis network. The reference is the Gaussian of the distance in
// double, exp(-(x - c)^2 / (2 s^2)), with the centres c = low + i (high - low) / (n - 1) and the width s the spacing unless the
// width is given. A basis function is read through the output: the weight of one centre is 1 and the others are 0.
//
// Bounds, derived before the run (the argument a = d^2 / (2 s^2) and the value phi = exp(-a)):
// - Float, the 4 centres on [-1, 1] (h = s = 2/3, 1 / (2 s^2) = 9/8, d <= 2, a <= 4.5). A centre and the input are rounded to float
//   (error 3e-7 in d each, with the rounding of the spacing). The error of a from d is 2 d 9/8 * 3e-7 <= 1.4e-6. The float
//   rounding of a, about 3 operations on a value of 4.5, is 8e-7. ConstexprMath::Exponential is 1e-6 relative (ConstexprMath.h).
//   The error of phi is at most phi (1.4e-6 + 8e-7 + 1e-6) <= 3.2e-6, so the bound per basis value is 5e-6. An output of weights
//   w is bounded by 6e-6 sum |w_i|, the sum's own rounding (4 terms of 6e-8 relative) included.
// - Double, the 8 centres on [-3.5, 3.5] (h = s = 1, 1 / (2 s^2) = 1/2, d <= 7, a <= 24.5). The exponential is 1e-14 relative and
//   the argument's rounding is 1e-15 relative of a, so the error of phi is at most 3e-14 absolute. The bound is 1e-13 per basis
//   value and 1e-13 sum |w_i| for an output.
// - Float, the 3 by 3 grid on [-1, 1]^2 (h = s = 1, d <= 2 per axis, a <= 2): the same argument as the 1-D float case with a smaller
//   argument, so the bound 5e-6 holds per basis value (phi is a product of two values, each within 5e-6 of its reference, so the
//   product is within 1e-5, the bound used for the 2-D basis).


namespace {


// The Gaussian of the reference, in double.
double Gaussian(double x, double centre, double width) {
	double d = x - centre;
	return std::exp(-d * d / (2.0 * width * width));
}


// The float four-centre network of the smallest configuration.
using FloatFour = Learning::RadialBasisNetwork<+[] {
	return Learning::RadialBasisBuilder<float>()
		.Centres(4, -1.0f, 1.0f);
}>;


// The same grid with a width other than the spacing.
using FloatFourWide = Learning::RadialBasisNetwork<+[] {
	return Learning::RadialBasisBuilder<float>()
		.Centres(4, -1.0f, 1.0f)
		.Width(0.3f);
}>;


// The double eight-centre network of the largest configuration's grid.
using DoubleEight = Learning::RadialBasisNetwork<+[] {
	return Learning::RadialBasisBuilder<double>()
		.Centres(8, -3.5, 3.5);
}>;


// A two-dimensional float grid: three centres on each axis.
using FloatGrid = Learning::RadialBasisNetwork<+[] {
	return Learning::RadialBasisBuilder<float>()
		.Centres(3, 3, -1.0f, 1.0f, -1.0f, 1.0f);
}>;


// Sets every weight to zero, then the weight at index to one.
template<typename Network>
void SetUnitWeight(Network& network, std::uint32_t index, std::uint32_t count) {
	for (std::uint32_t k = 0; k < count; ++k) {
		ResultStatus status = network.SetWeight(k, k == index ? 1.0 : 0.0);
		VHAL_CHECK(status == ResultStatus::ok);
	}
}


// The largest error of the basis functions of a one-dimensional grid over its interval, sampled at 41 points per centre.
template<typename Network>
double MaxBasisError1D(Network& network, double low, double high, std::uint32_t count, double width) {
	double spacing = (high - low) / static_cast<double>(count - 1);
	double scale = width > 0.0 ? width : spacing;
	double worst = 0.0;
	for (std::uint32_t i = 0; i < count; ++i) {
		SetUnitWeight(network, i, count);
		for (int step = 0; step <= 40; ++step) {
			double x = low + (high - low) * static_cast<double>(step) / 40.0;
			network.Update(static_cast<typename Network::ValueType>(x));
			double reference = Gaussian(x, low + static_cast<double>(i) * spacing, scale);
			double error = std::fabs(static_cast<double>(network.Output()) - reference);
			worst = std::max(worst, error);
		}
	}
	return worst;
}


// The largest error of the output of a one-dimensional grid with the given weights, against the weighted reference sum.
template<typename Network>
double MaxOutputError1D(Network& network, double low, double high, std::uint32_t count, const double* weights) {
	double spacing = (high - low) / static_cast<double>(count - 1);
	double worst = 0.0;
	for (std::uint32_t k = 0; k < count; ++k) {
		ResultStatus status = network.SetWeight(k, weights[k]);
		VHAL_CHECK(status == ResultStatus::ok);
	}
	for (int step = 0; step <= 60; ++step) {
		double x = low + (high - low) * static_cast<double>(step) / 60.0;
		network.Update(static_cast<typename Network::ValueType>(x));
		double reference = 0.0;
		for (std::uint32_t k = 0; k < count; ++k) {
			reference += weights[k] * Gaussian(x, low + static_cast<double>(k) * spacing, spacing);
		}
		double error = std::fabs(static_cast<double>(network.Output()) - reference);
		worst = std::max(worst, error);
	}
	return worst;
}


// The largest error of the basis functions of the two-dimensional grid on [-1, 1]^2, with unit spacing and width.
template<typename Network>
double MaxBasisError2D(Network& network) {
	double worst = 0.0;
	for (std::uint32_t i = 0; i < 3; ++i) {
		for (std::uint32_t j = 0; j < 3; ++j) {
			SetUnitWeight(network, i * 3 + j, 9);
			for (int stepX = 0; stepX <= 10; ++stepX) {
				for (int stepY = 0; stepY <= 10; ++stepY) {
					double x = -1.0 + 0.2 * static_cast<double>(stepX);
					double y = -1.0 + 0.2 * static_cast<double>(stepY);
					network.Update(static_cast<float>(x), static_cast<float>(y));
					double reference = Gaussian(x, -1.0 + static_cast<double>(i), 1.0) * Gaussian(y, -1.0 + static_cast<double>(j), 1.0);
					double error = std::fabs(static_cast<double>(network.Output()) - reference);
					worst = std::max(worst, error);
				}
			}
		}
	}
	return worst;
}


// Each float basis function is within 5e-6 of the reference over the interval (the bound of the header comment).
void CheckFloatBasis() {
	FloatFour network;
	double worst = MaxBasisError1D(network, -1.0, 1.0, 4, 0.0);
	VHAL_CHECK(worst <= 5e-6);
}


// With a width of 0.3 (1 / (2 s^2) = 5.56, a <= 22.2): the absolute error of phi = e^(-a) is e^(-a) times the error of a plus
// the exponential's 1e-6 relative. The error of a is 1.8e-7 a from the float rounding and 3.3e-6 d = 1.4e-6 sqrt(a) from the
// rounding of d (5.56 * 2 d * 3e-7). The maximum of e^(-a) (1.8e-7 a + 1.4e-6 sqrt(a) + 1e-6) over a >= 0 is below 1.5e-6, so the
// bound 5e-6 of the first case holds here too.
void CheckFloatWideBasis() {
	FloatFourWide network;
	double worst = MaxBasisError1D(network, -1.0, 1.0, 4, 0.3);
	VHAL_CHECK(worst <= 5e-6);
}


// Each double basis function is within 1e-13 of the reference over the interval.
void CheckDoubleBasis() {
	DoubleEight network;
	double worst = MaxBasisError1D(network, -3.5, 3.5, 8, 0.0);
	VHAL_CHECK(worst <= 1e-13);
}


// The float output is within 6e-6 sum |w| of the weighted reference.
void CheckFloatOutput() {
	FloatFour network;
	double weights[4] = {0.5, -1.25, 2.0, 0.75};
	double worst = MaxOutputError1D(network, -1.0, 1.0, 4, weights);
	VHAL_CHECK(worst <= 6e-6 * (0.5 + 1.25 + 2.0 + 0.75));
}


// The double output is within 1e-13 sum |w| of the weighted reference.
void CheckDoubleOutput() {
	DoubleEight network;
	double weights[8] = {};
	for (std::uint32_t k = 0; k < 8; ++k) {
		weights[k] = std::sin(static_cast<double>(k) + 0.5);
	}
	double sumAbs = 0.0;
	for (std::uint32_t k = 0; k < 8; ++k) {
		sumAbs += std::fabs(weights[k]);
	}
	double worst = MaxOutputError1D(network, -3.5, 3.5, 8, weights);
	VHAL_CHECK(worst <= 1e-13 * sumAbs);
}


// The input outside the grid is clamped to the grid, so the output at 5 is the output at the last centre.
void CheckInputClamp() {
	FloatFour network;
	for (std::uint32_t k = 0; k < 4; ++k) {
		ResultStatus status = network.SetWeight(k, 0.25 * static_cast<double>(k) - 0.4);
		VHAL_CHECK(status == ResultStatus::ok);
	}
	network.Update(5.0f);
	float beyond = network.Output();
	network.Update(1.0f);
	float atEdge = network.Output();
	VHAL_CHECK(beyond == atEdge);
	network.Update(-7.0f);
	float below = network.Output();
	network.Update(-1.0f);
	float atLowEdge = network.Output();
	VHAL_CHECK(below == atLowEdge);
}


// The two-dimensional output is the product of the two axes' basis functions: each product is within 1e-5 of its reference.
void CheckTwoDimensionalBasis() {
	FloatGrid network;
	double worst = MaxBasisError2D(network);
	VHAL_CHECK(worst <= 1e-5);
}


// A refused value returns its status and keeps the old value: a bad index, a value that is not finite, and a value beyond the type.
void CheckSetterRefusals() {
	FloatFour network;
	ResultStatus status = network.SetWeight(0, 0.5);
	VHAL_CHECK(status == ResultStatus::ok);
	network.Update(0.25f);
	float before = network.Output();

	status = network.SetWeight(4, 1.0);
	VHAL_CHECK(status == ResultStatus::invalidParameter);
	status = network.SetWeight(0, std::numeric_limits<double>::quiet_NaN());
	VHAL_CHECK(status == ResultStatus::invalidParameter);
	status = network.SetWeight(0, std::numeric_limits<double>::infinity());
	VHAL_CHECK(status == ResultStatus::invalidParameter);
	status = network.SetWeight(0, 1e300);
	VHAL_CHECK(status == ResultStatus::outOfRange);

	network.Update(0.25f);
	VHAL_CHECK(network.Output() == before);
}


}


int main() {
	CheckFloatBasis();
	CheckFloatWideBasis();
	CheckDoubleBasis();
	CheckFloatOutput();
	CheckDoubleOutput();
	CheckInputClamp();
	CheckTwoDimensionalBasis();
	CheckSetterRefusals();
	return VhalCheck::Finish("TestRadialBasisValues");
}
