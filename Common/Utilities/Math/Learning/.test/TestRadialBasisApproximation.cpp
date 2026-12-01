#include <Utilities/Math/Learning/RadialBasisNetwork.h>
#include <Utilities/Math/Matrix/Lu.h>
#include <Utilities/Math/Matrix/Matrix.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>


// Host tests of the approximation by the radial-basis network: exact interpolation of the grid values by solving Phi w = f with
// LuDecomposition, in double. Two checks.
//
// 1. Exact representation (a bound derived here). The target is in the span of the basis: f(x) = sum_j c_j phi_j(x) with the 8 centres
//    on [-1, 1] (h = s = 2/7) and the known weights c. Its grid values are f_i = sum_j Phi_ij c_j, with Phi_ij = phi_j(c_i). The solve
//    must return c. Phi is symmetric Toeplitz with the symbol 1 + 2 sum_{k>=1} exp(-k^2 / 2) cos(k w); its minimum is at w = pi,
//    1 + 2 (-0.60653 + 0.13534 - 0.01111 + 0.00034) = 0.0361, and its maximum at w = 0 is 2.5066. The eigenvalues of a finite section
//    lie in the range of the symbol, so cond(Phi) <= 70. The backward error of the LU solve is about cond eps |w| with |w| the sum of
//    the weights (at most 8 times 0.9), about 3e-13. The bound on each weight is 1e-10 (a margin of 300). The output with the solved
//    weights differs from f by at most sum_j |dw_j| phi_j(x) <= 8e-10, plus the basis error of double (1e-13), so the bound is 1e-9.
//
// 2. Interpolation of sin(x) on [-pi, pi] (a test function, not a plant) with N centres at spacing h and width s = h, for N = 8, 16 and
//    32. The error is measured over the interval (401 points). The constants of the Gaussian interpolation bound of Schaback (1995) and
//    Wendland (2005) are not used, so no bound is claimed here. The test checks only that the measured error
//    falls as the grid is refined: the error at 16 centres is below that at 8, and the error at 32 is below that at 16. It is a
//    measurement of the rate, not a bound.


namespace {


// The Gaussian of the reference, in double.
double Gaussian(double x, double centre, double width) {
	double d = x - centre;
	return std::exp(-d * d / (2.0 * width * width));
}


// The 8-centre double network on [-1, 1]: the width is the spacing 2/7.
using Exact8 = Learning::RadialBasisNetwork<+[] {
	return Learning::RadialBasisBuilder<double>()
		.Centres(8, -1.0, 1.0);
}>;


// The sine networks on [-pi, pi] with 8, 16 and 32 centres (the width is the spacing).
using Sine8 = Learning::RadialBasisNetwork<+[] {
	return Learning::RadialBasisBuilder<double>()
		.Centres(8, -3.14159265358979323846, 3.14159265358979323846);
}>;


using Sine16 = Learning::RadialBasisNetwork<+[] {
	return Learning::RadialBasisBuilder<double>()
		.Centres(16, -3.14159265358979323846, 3.14159265358979323846);
}>;


using Sine32 = Learning::RadialBasisNetwork<+[] {
	return Learning::RadialBasisBuilder<double>()
		.Centres(32, -3.14159265358979323846, 3.14159265358979323846);
}>;


// The exact representation: the solved weights are the known weights, and the output is the target.
void CheckExactRepresentation() {
	constexpr std::size_t count = 8;
	const double spacing = 2.0 / 7.0;
	const double known[count] = {0.3, -0.5, 0.8, 0.1, -0.2, 0.6, -0.9, 0.4};

	Matrix<count, count, double> phi;
	ColumnVector<count, double> values;
	for (std::size_t i = 0; i < count; ++i) {
		double centreI = -1.0 + static_cast<double>(i) * spacing;
		values.elements[i] = 0.0;
		for (std::size_t j = 0; j < count; ++j) {
			double centreJ = -1.0 + static_cast<double>(j) * spacing;
			phi(i, j) = Gaussian(centreI, centreJ, spacing);
			values.elements[i] += phi(i, j) * known[j];
		}
	}

	Result<LuDecomposition<count, double>, ResultStatus> factored = LuDecomposition<count, double>::Factor(phi);
	VHAL_CHECK(factored.IsOk());
	ColumnVector<count, double> solved = factored.Value().Solve(values);
	for (std::size_t j = 0; j < count; ++j) {
		VHAL_CHECK(std::fabs(solved.elements[j] - known[j]) <= 1e-10);
	}

	Exact8 network;
	for (std::size_t j = 0; j < count; ++j) {
		ResultStatus status = network.SetWeight(static_cast<std::uint32_t>(j), solved.elements[j]);
		VHAL_CHECK(status == ResultStatus::ok);
	}
	for (int step = 0; step <= 40; ++step) {
		double x = -1.0 + 2.0 * static_cast<double>(step) / 40.0;
		double target = 0.0;
		for (std::size_t j = 0; j < count; ++j) {
			target += known[j] * Gaussian(x, -1.0 + static_cast<double>(j) * spacing, spacing);
		}
		network.Update(x);
		VHAL_CHECK(std::fabs(network.Output() - target) <= 1e-9);
	}
}


// Interpolates sin(x) on [-pi, pi] with N centres (the width is the spacing), and returns the largest error of the network over the
// interval, sampled at 401 points. The network's weights are the solution of Phi w = f at the centres.
template<std::size_t N, typename Network>
double SineInterpolationError(Network& network) {
	const double pi = 3.14159265358979323846;
	const double spacing = 2.0 * pi / static_cast<double>(N - 1);

	Matrix<N, N, double> phi;
	ColumnVector<N, double> values;
	for (std::size_t i = 0; i < N; ++i) {
		double centreI = -pi + static_cast<double>(i) * spacing;
		values.elements[i] = std::sin(centreI);
		for (std::size_t j = 0; j < N; ++j) {
			double centreJ = -pi + static_cast<double>(j) * spacing;
			phi(i, j) = Gaussian(centreI, centreJ, spacing);
		}
	}

	Result<LuDecomposition<N, double>, ResultStatus> factored = LuDecomposition<N, double>::Factor(phi);
	VHAL_CHECK(factored.IsOk());
	ColumnVector<N, double> solved = factored.Value().Solve(values);
	for (std::size_t j = 0; j < N; ++j) {
		ResultStatus status = network.SetWeight(static_cast<std::uint32_t>(j), solved.elements[j]);
		VHAL_CHECK(status == ResultStatus::ok);
	}

	double worst = 0.0;
	for (int step = 0; step <= 400; ++step) {
		double x = -pi + 2.0 * pi * static_cast<double>(step) / 400.0;
		network.Update(x);
		worst = std::max(worst, std::fabs(network.Output() - std::sin(x)));
	}
	return worst;
}


// The measured interpolation error falls as the grid is refined (no bound is claimed: see the header comment).
void CheckSineInterpolationRate() {
	Sine8 network8;
	Sine16 network16;
	Sine32 network32;
	double error8 = SineInterpolationError<8>(network8);
	double error16 = SineInterpolationError<16>(network16);
	double error32 = SineInterpolationError<32>(network32);
	std::printf("sine interpolation, width = spacing: error 8 centres %.3e, 16 centres %.3e, 32 centres %.3e\n", error8, error16, error32);
	std::printf("measured rate in the spacing h: 8 to 16 centres %.2f, 16 to 32 centres %.2f\n", std::log2(error8 / error16),
		std::log2(error16 / error32));
	VHAL_CHECK(error16 < error8);
	VHAL_CHECK(error32 < error16);
}


}


int main() {
	CheckExactRepresentation();
	CheckSineInterpolationRate();
	return VhalCheck::Finish("TestRadialBasisApproximation");
}
