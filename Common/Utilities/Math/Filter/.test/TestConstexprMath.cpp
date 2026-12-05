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


// The largest relative error of ConstexprMath::Expm1<T> against std::expm1 over the grid of [lower, upper]. A grid point at x = 0 has
// a zero reference, where the relative error is 0 / 0: the comparison is false for NaN, so that point is not counted.
template<std::floating_point T>
double MaxExpm1Error(double lower, double upper, int steps) {
	double worst = 0.0;
	for (int step = 0; step <= steps; ++step) {
		double x = lower + (upper - lower) * step / steps;
		T value = static_cast<T>(x);
		double reference = std::expm1(static_cast<double>(value));
		double error = std::fabs(static_cast<double>(ConstexprMath::Expm1<T>(value)) - reference) / std::fabs(reference);
		if (error > worst) {
			worst = error;
		}
	}
	return worst;
}


void CheckExpm1SmallDouble() {
	// The series region: the relative error is a few roundings of the series (14 terms) and the product.
	VHAL_CHECK(MaxExpm1Error<double>(-0.5, 0.5, 20000) <= 2e-15);
	VHAL_CHECK(MaxExpm1Error<double>(1e-12, 0.5, 2000) <= 2e-15);
}


void CheckExpm1SmallFloat() {
	VHAL_CHECK(MaxExpm1Error<float>(-0.5, 0.5, 20000) <= 2e-6);
}


void CheckExpm1Beyond() {
	VHAL_CHECK(MaxExpm1Error<double>(-3.0, -0.5, 4000) <= 1e-13);
	VHAL_CHECK(MaxExpm1Error<double>(0.5, 3.0, 4000) <= 1e-13);
}


void CheckExpm1AtCompileTime() {
	constexpr double value = ConstexprMath::Expm1<double>(1e-3);
	VHAL_CHECK_NEAR(value, std::expm1(1e-3), 1e-18);
}


// The largest absolute error of ConstexprMath::Sine<T> and Cosine<T> against the library over [lower, upper].
template<std::floating_point T>
double MaxTrigError(double lower, double upper, int steps) {
	double worst = 0.0;
	for (int step = 0; step <= steps; ++step) {
		double x = lower + (upper - lower) * step / steps;
		T value = static_cast<T>(x);
		double sineError = std::fabs(static_cast<double>(ConstexprMath::Sine<T>(value)) - std::sin(static_cast<double>(value)));
		double cosineError = std::fabs(static_cast<double>(ConstexprMath::Cosine<T>(value)) - std::cos(static_cast<double>(value)));
		worst = std::fmax(worst, std::fmax(sineError, cosineError));
	}
	return worst;
}


void CheckSineCosineDouble() {
	VHAL_CHECK(MaxTrigError<double>(-2.0 * pi, 2.0 * pi, 40000) <= 1e-15);
}


void CheckSineCosineFloat() {
	VHAL_CHECK(MaxTrigError<float>(-2.0 * pi, 2.0 * pi, 40000) <= 2e-6);
}


void CheckSineCosineAtCompileTime() {
	constexpr double value = ConstexprMath::Sine<double>(pi / 6.0);
	VHAL_CHECK_NEAR(value, 0.5, 1e-15);
}


// The largest absolute error of ConstexprMath::SquareRoot<T> (relative to the root) and Arctangent<T> over [lower, upper].
template<std::floating_point T>
double MaxSquareRootError(double lower, double upper, int steps) {
	double worst = 0.0;
	for (int step = 0; step <= steps; ++step) {
		double x = lower + (upper - lower) * step / steps;
		T value = static_cast<T>(x);
		double reference = std::sqrt(static_cast<double>(value));
		double error = std::fabs(static_cast<double>(ConstexprMath::SquareRoot<T>(value)) - reference) / reference;
		worst = std::fmax(worst, error);
	}
	return worst;
}


template<std::floating_point T>
double MaxArctangentError(double lower, double upper, int steps) {
	double worst = 0.0;
	for (int step = 0; step <= steps; ++step) {
		double x = lower + (upper - lower) * step / steps;
		T value = static_cast<T>(x);
		double error = std::fabs(static_cast<double>(ConstexprMath::Arctangent<T>(value)) - std::atan(static_cast<double>(value)));
		worst = std::fmax(worst, error);
	}
	return worst;
}


template<std::floating_point T>
double MaxArctangent2Error(double lower, double upper, int steps) {
	double worst = 0.0;
	for (int i = 0; i <= steps; ++i) {
		for (int j = 0; j <= steps; ++j) {
			double y = lower + (upper - lower) * i / steps;
			double x = lower + (upper - lower) * j / steps;
			if (x == 0.0 && y == 0.0) {
				continue;
			}
			T yValue = static_cast<T>(y);
			T xValue = static_cast<T>(x);
			double error = std::fabs(static_cast<double>(ConstexprMath::Arctangent2<T>(yValue, xValue))
				- std::atan2(static_cast<double>(yValue), static_cast<double>(xValue)));
			worst = std::fmax(worst, error);
		}
	}
	return worst;
}


void CheckSquareRootDouble() {
	VHAL_CHECK(MaxSquareRootError<double>(1e-6, 1e6, 20000) <= 4e-16);
	VHAL_CHECK_NEAR(ConstexprMath::SquareRoot<double>(0.0), 0.0, 0.0);
}


// The extremes of the range: the smallest subnormal, the smallest normal, the largest finite, and the powers of two on both sides of
// the scaling's limits. The relative error against std::sqrt is at most 4e-16 for every one of them.
void CheckSquareRootExtremes() {
	const double values[] = {
		std::numeric_limits<double>::denorm_min(),
		std::numeric_limits<double>::min(),
		std::numeric_limits<double>::max(),
		std::ldexp(1.0, -244),
		std::ldexp(1.0, -1000),
		std::ldexp(1.0, 250),
		std::ldexp(1.0, 300),
		std::ldexp(1.0, 1000),
		std::ldexp(1.0, 1023),
	};
	for (double value : values) {
		double relative = std::fabs(ConstexprMath::SquareRoot<double>(value) - std::sqrt(value)) / std::sqrt(value);
		VHAL_CHECK(relative <= 4e-16);
	}
	const float floatValues[] = {
		std::numeric_limits<float>::denorm_min(),
		std::numeric_limits<float>::min(),
		std::numeric_limits<float>::max(),
		std::ldexp(1.0f, -120),
		std::ldexp(1.0f, 120),
	};
	for (float value : floatValues) {
		double relative = std::fabs(static_cast<double>(ConstexprMath::SquareRoot<float>(value)) - std::sqrt(static_cast<double>(value)))
			/ std::sqrt(static_cast<double>(value));
		VHAL_CHECK(relative <= 1.2e-7);
	}
}


void CheckArctangentDouble() {
	VHAL_CHECK(MaxArctangentError<double>(-100.0, 100.0, 40000) <= 1e-15);
	VHAL_CHECK(MaxArctangent2Error<double>(-3.0, 3.0, 300) <= 1e-15);
}


void CheckArctangentFloat() {
	VHAL_CHECK(MaxArctangentError<float>(-100.0, 100.0, 40000) <= 1e-6);
	VHAL_CHECK(MaxArctangent2Error<float>(-3.0, 3.0, 300) <= 1e-6);
}


void CheckArctangentAtCompileTime() {
	constexpr double value = ConstexprMath::Arctangent2<double>(1.0, -1.0);
	VHAL_CHECK_NEAR(value, 3.0 * pi / 4.0, 1e-15);
}


// The largest relative error of ConstexprMath::Logarithm<T> over the grid of x in [lower, upper]. The bound is the relative
// error of a value at least 1, so a reference near zero is not used.
template<std::floating_point T>
double MaxLogarithmError(double lower, double upper, int steps) {
	double worst = 0.0;
	for (int step = 0; step <= steps; ++step) {
		double x = lower * std::pow(upper / lower, static_cast<double>(step) / steps);
		T value = static_cast<T>(x);
		double reference = std::log(static_cast<double>(value));
		if (std::fabs(reference) < 1e-3) {
			continue;
		}
		double error = std::fabs(static_cast<double>(ConstexprMath::Logarithm<T>(value)) - reference) / std::fabs(reference);
		if (error > worst) {
			worst = error;
		}
	}
	return worst;
}


// The largest relative error of ConstexprMath::CubeRoot<T> over the grid of x in [lower, upper].
template<std::floating_point T>
double MaxCubeRootError(double lower, double upper, int steps) {
	double worst = 0.0;
	for (int step = 0; step <= steps; ++step) {
		double x = lower * std::pow(upper / lower, static_cast<double>(step) / steps);
		T value = static_cast<T>(x);
		double reference = std::cbrt(static_cast<double>(value));
		double error = std::fabs(static_cast<double>(ConstexprMath::CubeRoot<T>(value)) - reference) / reference;
		if (error > worst) {
			worst = error;
		}
	}
	return worst;
}


void CheckLogarithmDouble() {
	VHAL_CHECK(MaxLogarithmError<double>(1e-6, 1e6, 12000) <= 1e-14);
}


void CheckLogarithmFloat() {
	VHAL_CHECK(MaxLogarithmError<float>(1e-6, 1e6, 12000) <= 1e-6);
}


// Every positive finite value is scaled into [1, 2) exactly, so the result is normal and the bound holds at the extremes too.
void CheckLogarithmExtremes() {
	const double doubleValues[] = {
		std::numeric_limits<double>::denorm_min(),
		std::numeric_limits<double>::min(),
		std::numeric_limits<double>::max(),
		1.0,
		2.0,
		0.5,
	};
	for (double value : doubleValues) {
		double reference = std::log(value);
		if (reference == 0.0) {
			VHAL_CHECK(ConstexprMath::Logarithm<double>(value) == 0.0);
			continue;
		}
		double relative = std::fabs(ConstexprMath::Logarithm<double>(value) - reference) / std::fabs(reference);
		VHAL_CHECK(relative <= 1e-14);
	}

	const float floatValues[] = {
		std::numeric_limits<float>::denorm_min(),
		std::numeric_limits<float>::min(),
		std::numeric_limits<float>::max(),
		1.0f,
		2.0f,
		0.5f,
	};
	for (float value : floatValues) {
		double reference = std::log(static_cast<double>(value));
		if (reference == 0.0) {
			VHAL_CHECK(ConstexprMath::Logarithm<float>(value) == 0.0f);
			continue;
		}
		double relative = std::fabs(static_cast<double>(ConstexprMath::Logarithm<float>(value)) - reference) / std::fabs(reference);
		VHAL_CHECK(relative <= 1e-6);
	}
}


void CheckLogarithmSpecialValues() {
	const double doubleInfinity = std::numeric_limits<double>::infinity();
	VHAL_CHECK(std::isnan(ConstexprMath::Logarithm<double>(std::nan(""))));
	VHAL_CHECK(std::isnan(ConstexprMath::Logarithm<double>(-1.0)));
	VHAL_CHECK(ConstexprMath::Logarithm<double>(0.0) == -doubleInfinity);
	VHAL_CHECK(ConstexprMath::Logarithm<double>(doubleInfinity) == doubleInfinity);
}


void CheckLogarithmAtCompileTime() {
	constexpr double value = ConstexprMath::Logarithm<double>(10.0);
	VHAL_CHECK_NEAR(value, std::log(10.0), 1e-14);
}


void CheckCubeRootDouble() {
	VHAL_CHECK(MaxCubeRootError<double>(1e-6, 1e6, 12000) <= 1e-14);
}


void CheckCubeRootFloat() {
	VHAL_CHECK(MaxCubeRootError<float>(1e-6, 1e6, 12000) <= 1e-6);
}


void CheckCubeRootExtremes() {
	const double doubleValues[] = {
		std::numeric_limits<double>::denorm_min(),
		std::numeric_limits<double>::min(),
		std::numeric_limits<double>::max(),
		-1e6,
		-1e-6,
	};
	for (double value : doubleValues) {
		double reference = std::cbrt(value);
		double relative = std::fabs(ConstexprMath::CubeRoot<double>(value) - reference) / std::fabs(reference);
		VHAL_CHECK(relative <= 1e-14);
	}

	const float floatValues[] = {
		std::numeric_limits<float>::denorm_min(),
		std::numeric_limits<float>::min(),
		std::numeric_limits<float>::max(),
		-1e6f,
		-1e-6f,
	};
	for (float value : floatValues) {
		double reference = std::cbrt(static_cast<double>(value));
		double relative = std::fabs(static_cast<double>(ConstexprMath::CubeRoot<float>(value)) - reference) / std::fabs(reference);
		VHAL_CHECK(relative <= 1e-6);
	}
}


void CheckCubeRootSpecialValues() {
	const double doubleInfinity = std::numeric_limits<double>::infinity();
	VHAL_CHECK(std::isnan(ConstexprMath::CubeRoot<double>(std::nan(""))));
	VHAL_CHECK(ConstexprMath::CubeRoot<double>(0.0) == 0.0);
	VHAL_CHECK(ConstexprMath::CubeRoot<double>(doubleInfinity) == doubleInfinity);
	VHAL_CHECK(ConstexprMath::CubeRoot<double>(-doubleInfinity) == -doubleInfinity);
}


void CheckCubeRootAtCompileTime() {
	constexpr double value = ConstexprMath::CubeRoot<double>(27.0);
	VHAL_CHECK_NEAR(value, 3.0, 1e-14);
}


}


int main() {
	CheckExpm1SmallDouble();
	CheckExpm1SmallFloat();
	CheckExpm1Beyond();
	CheckExpm1AtCompileTime();
	CheckSineCosineDouble();
	CheckSineCosineFloat();
	CheckSineCosineAtCompileTime();
	CheckSquareRootDouble();
	CheckSquareRootExtremes();
	CheckArctangentDouble();
	CheckArctangentFloat();
	CheckArctangentAtCompileTime();
	CheckLogarithmDouble();
	CheckLogarithmFloat();
	CheckLogarithmExtremes();
	CheckLogarithmSpecialValues();
	CheckLogarithmAtCompileTime();
	CheckCubeRootDouble();
	CheckCubeRootFloat();
	CheckCubeRootExtremes();
	CheckCubeRootSpecialValues();
	CheckCubeRootAtCompileTime();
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
