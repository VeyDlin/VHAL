#include <VHAL.h>
#include <Utilities/Math/ConstexprMath.h>
#include <VhalCheck.h>
#include <cmath>
#include <limits>


// Host tests of the constexpr tangent and exponential against libm. The bounds are the stated accuracy of the wiki page, set from the
// error analysis of the series and the rounding of the type before the test ran.


namespace {


constexpr double pi = 3.14159265358979323846;


// The largest relative error of ConstexprMath::Tangent<T> over the grid of x in [lower, upper].
template<std::floating_point T>
double MaxTangentError(double lower, double upper, int steps) {
	double worst = 0.0;
	for (int step = 0; step <= steps; ++step) {
		double x = lower + (upper - lower) * step / steps;
		T value = static_cast<T>(x);
		double reference = std::tan(static_cast<double>(value));
		double error = std::fabs(static_cast<double>(ConstexprMath::Tangent<T>(value)) - reference) / std::fabs(reference);
		if (error > worst) {
			worst = error;
		}
	}
	return worst;
}


// The largest relative error of ConstexprMath::Exponential<T> over the grid of x in [lower, upper].
template<std::floating_point T>
double MaxExponentialError(double lower, double upper, int steps) {
	double worst = 0.0;
	for (int step = 0; step <= steps; ++step) {
		double x = lower + (upper - lower) * step / steps;
		T value = static_cast<T>(x);
		double reference = std::exp(static_cast<double>(value));
		double error = std::fabs(static_cast<double>(ConstexprMath::Exponential<T>(value)) - reference) / reference;
		if (error > worst) {
			worst = error;
		}
	}
	return worst;
}


void CheckTangentFloatUpToQuarterPi() {
	// The design range: x = pi f / fs with f below fs / 4 is below pi / 4.
	double worst = MaxTangentError<float>(1e-3, pi / 4.0, 4000);
	VHAL_CHECK(worst <= 2e-6);
}


void CheckTangentFloatAboveQuarterPi() {
	double worst = MaxTangentError<float>(pi / 4.0, 1.4, 4000);
	VHAL_CHECK(worst <= 2e-6);
}


void CheckTangentDoubleUpToOnePointFour() {
	double worst = MaxTangentError<double>(1e-3, 1.4, 4000);
	VHAL_CHECK(worst <= 1e-13);
}


void CheckTangentAtZeroAndSign() {
	VHAL_CHECK_NEAR(ConstexprMath::Tangent<double>(0.0), 0.0, 0.0);
	VHAL_CHECK_NEAR(ConstexprMath::Tangent<double>(-0.5), std::tan(-0.5), 1e-13);
	VHAL_CHECK_NEAR(ConstexprMath::Tangent<float>(-0.5f), std::tan(-0.5), 2e-6);
}


void CheckTangentAtCompileTime() {
	// A constant expression: the function runs in the compiler, with no libm call.
	constexpr float value = ConstexprMath::Tangent<float>(0.5f);
	VHAL_CHECK_NEAR(value, std::tan(0.5), 2e-6);
}


void CheckExponentialFloat() {
	double worst = MaxExponentialError<float>(-80.0, 80.0, 3200);
	VHAL_CHECK(worst <= 1e-6);
}


void CheckExponentialDouble() {
	double worst = MaxExponentialError<double>(-80.0, 80.0, 3200);
	VHAL_CHECK(worst <= 1e-14);
}


// The filter's argument is -2 pi fc dt, so it lies in [-80, 0]. The same bounds, on a grid finer than the one over [-80, 80].
void CheckExponentialFilterRange() {
	double floatWorst = MaxExponentialError<float>(-80.0, 0.0, 20000);
	VHAL_CHECK(floatWorst <= 1e-6);
	double doubleWorst = MaxExponentialError<double>(-80.0, 0.0, 20000);
	VHAL_CHECK(doubleWorst <= 1e-14);
}


// Beyond |x| = 80 the reduction and the series have the same error as inside it, since the reduced argument does not depend on k,
// and 2^k is applied exactly. Its bound is therefore the bound of [-80, 80]. The ranges run to the limits of the normal numbers:
// float up to 128 ln 2 and down to -126 ln 2, double up to 1024 ln 2 and down to -1022 ln 2 (the results are normal there).
void CheckExponentialBeyondEighty() {
	// The grids reach the top k of each type (128 for float from x = 88.4, 1024 for double from x = 709.4).
	VHAL_CHECK(MaxExponentialError<float>(80.0, 88.72, 4000) <= 1e-6);
	VHAL_CHECK(MaxExponentialError<float>(-87.33, -80.0, 2000) <= 1e-6);
	VHAL_CHECK(MaxExponentialError<double>(80.0, 709.78, 20000) <= 1e-14);
	VHAL_CHECK(MaxExponentialError<double>(-708.39, -80.0, 20000) <= 1e-14);
}


// NaN is returned as NaN, the infinities give the limits, and an argument past a limit gives the limit of its side.
void CheckExponentialSpecialValues() {
	const float floatInfinity = std::numeric_limits<float>::infinity();
	const double doubleInfinity = std::numeric_limits<double>::infinity();

	VHAL_CHECK(std::isnan(ConstexprMath::Exponential<float>(std::nanf(""))));
	VHAL_CHECK(std::isnan(ConstexprMath::Exponential<double>(std::nan(""))));
	VHAL_CHECK(ConstexprMath::Exponential<float>(floatInfinity) == floatInfinity);
	VHAL_CHECK(ConstexprMath::Exponential<float>(-floatInfinity) == 0.0f);
	VHAL_CHECK(ConstexprMath::Exponential<double>(doubleInfinity) == doubleInfinity);
	VHAL_CHECK(ConstexprMath::Exponential<double>(-doubleInfinity) == 0.0);

	// Float: above 128 ln 2 = 88.72 the result is infinite, and below -126 ln 2 = -87.34 it is zero.
	VHAL_CHECK(ConstexprMath::Exponential<float>(89.0f) == floatInfinity);
	VHAL_CHECK(ConstexprMath::Exponential<float>(-88.0f) == 0.0f);
	VHAL_CHECK(ConstexprMath::Exponential<float>(1.0e30f) == floatInfinity);
	VHAL_CHECK(ConstexprMath::Exponential<float>(-1.0e30f) == 0.0f);

	// Double: above 1024 ln 2 = 709.78 the result is infinite, and below -1022 ln 2 = -708.40 it is zero.
	VHAL_CHECK(ConstexprMath::Exponential<double>(710.0) == doubleInfinity);
	VHAL_CHECK(ConstexprMath::Exponential<double>(-709.0) == 0.0);
	VHAL_CHECK(ConstexprMath::Exponential<double>(1.0e300) == doubleInfinity);
	VHAL_CHECK(ConstexprMath::Exponential<double>(-1.0e300) == 0.0);
}


void CheckExponentialAtZeroAndOne() {
	VHAL_CHECK_NEAR(ConstexprMath::Exponential<double>(0.0), 1.0, 0.0);
	VHAL_CHECK_NEAR(ConstexprMath::Exponential<float>(1.0f), std::exp(1.0), 1e-6);
}


void CheckExponentialAtCompileTime() {
	// The peaking design takes e^x for x = ln(10) dB / 40, with |x| below 3 in practice.
	constexpr double value = ConstexprMath::Exponential<double>(2.302585092994046);
	VHAL_CHECK_NEAR(value, 10.0, 1e-13);
}


}


int main() {
	CheckTangentFloatUpToQuarterPi();
	CheckTangentFloatAboveQuarterPi();
	CheckTangentDoubleUpToOnePointFour();
	CheckTangentAtZeroAndSign();
	CheckTangentAtCompileTime();
	CheckExponentialFloat();
	CheckExponentialDouble();
	CheckExponentialFilterRange();
	CheckExponentialBeyondEighty();
	CheckExponentialSpecialValues();
	CheckExponentialAtZeroAndOne();
	CheckExponentialAtCompileTime();
	return VhalCheck::Finish("TestConstexprMath");
}
