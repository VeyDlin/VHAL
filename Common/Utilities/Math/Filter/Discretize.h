#pragma once
#include <Utilities/Math/ConstexprMath.h>
#include <Utilities/Math/NumberRange.h>
#include <concepts>


// Discretization helpers of the filter sections: the pre-warped tangent of a cut-off frequency, and the first-order Tustin section.
// The arithmetic runs in SetupReal<T>, the setup type, so an IQ design computes in float and rounds once at the end.
namespace Discretize {


// The coefficients of a first-order section, y[n] = b0 x[n] + b1 x[n-1] - a1 y[n-1].
template<RealType T>
struct FirstOrderCoefficients {
	T b0 = T(1);
	T b1 = T(0);
	T a1 = T(0);
};


// K = tan(pi cutoffHz / sampleHz). The bilinear transform with this K maps the analogue cut-off of cutoffHz onto the digital one, so
// the RBJ formulas written with K are the bilinear designs with pre-warping at the cut-off. Valid for 0 < cutoffHz < sampleHz / 4,
// the design limit; the limit is not checked here.
template<std::floating_point T>
constexpr T Prewarp(T cutoffHz, T sampleHz) {
	return ConstexprMath::Tangent(static_cast<T>(3.14159265358979323846L) * cutoffHz / sampleHz);
}


// The Tustin (bilinear) design of H(s) = (b0 + b1 s) / (a0 + a1 s), where s is measured in units of the cut-off frequency, so the
// prototype's cut-off is at s = 1. The frequency is pre-warped: k is Prewarp(cutoffHz, sampleHz), and the substitution is
// s = (1 - z^-1) / (k (1 + z^-1)). The result is H(z) = (B0 + B1 z^-1) / (1 + A1 z^-1), the section of FirstOrderSection.
// The arguments are in the setup type (SetupReal<T>).
template<RealType T>
constexpr FirstOrderCoefficients<T> TustinFirstOrder(
	SetupReal<T> b0,
	SetupReal<T> b1,
	SetupReal<T> a0,
	SetupReal<T> a1,
	SetupReal<T> k) {
	using Real = SetupReal<T>;

	Real denominator = a0 * k + a1;

	FirstOrderCoefficients<T> result;
	result.b0 = RealFrom<T>((b0 * k + b1) / denominator);
	result.b1 = RealFrom<T>((b0 * k - b1) / denominator);
	result.a1 = RealFrom<T>((a0 * k - a1) / denominator);
	return result;
}


}
