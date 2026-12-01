#include <VHAL.h>
#include <Utilities/Math/IQMath/IQ.h>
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
//
// IQ24 (LSB = 2^-24 = 5.96e-8), the 4 centres on [-1, 1]. The reference is taken at the input the network receives (the IQ value, read
// back as a float), so the input adds no error. The errors of the basis value phi = exp(-a), a = d^2 inv:
// - The centre: the spacing 2/3 is rounded (0.5 LSB), i times it is rounded (0.5 LSB), so the centre is at most 2 LSB off; |d| <= 2, so
//   the error of a is 2 |d| inv 2 LSB = 2 * 2 * 1.125 * 1.19e-7 = 5.4e-7.
// - The width: the spacing is the width, rounded (0.5 LSB, relative 4.5e-8 of 2/3), and inv = 1 / (2 w w) has the errors of its rounded
//   products: |delta inv| <= 1.125 (2 * 4.5e-8 + 6.7e-8) + 3e-8 = 2.1e-7, and d^2 delta inv <= 4 * 2.1e-7 = 8.2e-7.
// - The argument arithmetic: 3 roundings of at most 0.5 LSB on values up to 4.5, so 1e-7.
// - The exponential: 2.2 LSB, 1.3e-7 (IQExp.h). The argument's error moves phi by at most itself (phi <= 1).
// The sum is 1.6e-6 at most, so the bound is 2e-6 per basis value, and 2e-6 sum |w_i| + 2.5e-7 for an output (four products and their
// sums, 8 roundings of 0.5 LSB, with the basis error of each term).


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


// The IQ24 network of the four centres on [-1, 1]. An IQ network needs the weight bound, so the bound is 1.
using IQFour = Learning::RadialBasisNetwork<+[] {
	return Learning::RadialBasisBuilder<IQ<24>>()
		.Centres(4, -1.0f, 1.0f)
		.WeightBound(1.0f);
}>;


// The input as the IQ network receives it, read back as a double.
double IQInput(float x) {
	return static_cast<double>(static_cast<float>(IQ<24>::FromFloat(x)));
}


// An IQ24 value as a double.
double IQAsDouble(IQ<24> value) {
	return static_cast<double>(static_cast<float>(value));
}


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


// Each IQ24 basis function is within 2e-6 of the reference at the input the network receives (the IQ bound of the header comment).
void CheckIQBasis() {
	IQFour network;
	for (std::uint32_t i = 0; i < 4; ++i) {
		for (std::uint32_t k = 0; k < 4; ++k) {
			ResultStatus status = network.SetWeight(k, k == i ? 1.0f : 0.0f);
			VHAL_CHECK(status == ResultStatus::ok);
		}
		for (int step = 0; step <= 40; ++step) {
			float x = -1.0f + 2.0f * static_cast<float>(step) / 40.0f;
			network.Update(IQ<24>::FromFloat(x));
			double reference = Gaussian(IQInput(x), -1.0 + static_cast<double>(i) * (2.0 / 3.0), 2.0 / 3.0);
			double error = std::fabs(IQAsDouble(network.Output()) - reference);
			VHAL_CHECK(error <= 2e-6);
		}
	}
}


// The IQ24 output with the weights 0.5, -0.25, 0.75 and -1 (sum of magnitudes 2.5): within 2e-6 per unit of weight, plus 2.5e-7 for
// the rounding of the products and the sums.
void CheckIQOutput() {
	IQFour network;
	const float weights[4] = {0.5f, -0.25f, 0.75f, -1.0f};
	for (std::uint32_t k = 0; k < 4; ++k) {
		ResultStatus status = network.SetWeight(k, weights[k]);
		VHAL_CHECK(status == ResultStatus::ok);
	}
	for (int step = 0; step <= 60; ++step) {
		float x = -1.0f + 2.0f * static_cast<float>(step) / 60.0f;
		network.Update(IQ<24>::FromFloat(x));
		double reference = 0.0;
		for (std::uint32_t k = 0; k < 4; ++k) {
			reference += static_cast<double>(weights[k]) * Gaussian(IQInput(x), -1.0 + static_cast<double>(k) * (2.0 / 3.0), 2.0 / 3.0);
		}
		double error = std::fabs(IQAsDouble(network.Output()) - reference);
		VHAL_CHECK(error <= 2e-6 * 2.5 + 2.5e-7);
	}
}


// The IQ setters: an index beyond the grid, a value that is not finite and a value beyond the bound are refused, and the weight bound
// is refused when it is below zero or when N W does not fit the type. A lowered bound clamps the weights already held, so the output
// is the output of a network that was set to the clamped value.
void CheckIQSetterRefusals() {
	IQFour network;
	VHAL_CHECK(network.SetWeight(4, 0.5f) == ResultStatus::invalidParameter);
	VHAL_CHECK(network.SetWeight(0, 1.5f) == ResultStatus::outOfRange);
	VHAL_CHECK(network.SetWeight(0, std::numeric_limits<float>::quiet_NaN()) == ResultStatus::invalidParameter);
	VHAL_CHECK(network.SetWeight(0, 1e30f) == ResultStatus::outOfRange);
	VHAL_CHECK(network.SetWeightBound(-1.0f) == ResultStatus::invalidParameter);
	VHAL_CHECK(network.SetWeightBound(1000.0f) == ResultStatus::outOfRange);

	IQFour clamped;
	VHAL_CHECK(clamped.SetWeight(0, 1.0f) == ResultStatus::ok);
	VHAL_CHECK(clamped.SetWeightBound(0.5f) == ResultStatus::ok);
	IQFour direct;
	VHAL_CHECK(direct.SetWeight(0, 0.5f) == ResultStatus::ok);
	clamped.Update(IQ<24>::FromFloat(0.25f));
	direct.Update(IQ<24>::FromFloat(0.25f));
	VHAL_CHECK(clamped.Output() == direct.Output());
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
	CheckIQBasis();
	CheckIQOutput();
	CheckIQSetterRefusals();
	return VhalCheck::Finish("TestRadialBasisValues");
}
