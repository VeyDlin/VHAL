#include <VHAL.h>
#include <Utilities/Math/ConstexprMath.h>
#include <VhalCheck.h>
#include <cmath>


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


// The largest relative error of ConstexprMath::Exponential<T> over the grid of x in [-80, 80].
template<std::floating_point T>
double MaxExponentialError(int steps) {
	double worst = 0.0;
	for (int step = 0; step <= steps; ++step) {
		double x = -80.0 + 160.0 * step / steps;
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
	double worst = MaxExponentialError<float>(3200);
	VHAL_CHECK(worst <= 1e-6);
}


void CheckExponentialDouble() {
	double worst = MaxExponentialError<double>(3200);
	VHAL_CHECK(worst <= 1e-14);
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
	CheckExponentialAtZeroAndOne();
	CheckExponentialAtCompileTime();
	return VhalCheck::Finish("TestConstexprMath");
}
