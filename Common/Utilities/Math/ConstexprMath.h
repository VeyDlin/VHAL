#pragma once
#include <concepts>
#include <limits>
#include <type_traits>


// Constexpr tangent and exponential. Both use only the arithmetic of their argument's type, so they run at compile time and at run
// time without libm. The accuracy is stated in the wiki page and measured by TestConstexprMath.cpp.
namespace ConstexprMath {


namespace Detail {


// sin(x) for |x| <= pi/4, from the Taylor series x - x^3/3! + x^5/5! - ... The series is evaluated from the highest term down (Horner),
// so the sum stays near one. Twelve terms reach x^25, which is below the rounding of the type for |x| <= pi/4.
template<std::floating_point T>
constexpr T SineSeries(T x) {
	T xSquared = x * x;
	T sum = T(1);
	for (int n = 12; n >= 1; --n) {
		sum = T(1) - xSquared * sum / static_cast<T>((2 * n) * (2 * n + 1));
	}
	return x * sum;
}


// cos(x) for |x| <= pi/4, from the Taylor series 1 - x^2/2! + x^4/4! - ..., evaluated by Horner as SineSeries is.
template<std::floating_point T>
constexpr T CosineSeries(T x) {
	T xSquared = x * x;
	T sum = T(1);
	for (int n = 12; n >= 1; --n) {
		sum = T(1) - xSquared * sum / static_cast<T>((2 * n - 1) * (2 * n));
	}
	return sum;
}


// 2^exponent by repeated squaring. The base reaches 2^(2^m) only for the highest bit m of the exponent, so no intermediate
// overflows while |exponent| <= 127 for float and <= 1023 for double, the range Exponential uses. A negative exponent gives the
// reciprocal, which is exact for every power of two it is given.
template<std::floating_point T>
constexpr T PowerOfTwo(int exponent) {
	bool negative = exponent < 0;
	int remaining = negative ? -exponent : exponent;
	T result = T(1);
	T base = T(2);
	while (remaining > 0) {
		if ((remaining & 1) != 0) {
			result *= base;
		}
		remaining >>= 1;
		if (remaining > 0) {
			base *= base;
		}
	}
	return negative ? T(1) / result : result;
}


}


// tan(x) for x in (-pi/2, pi/2). For |x| <= pi/4 it is sin(x) / cos(x) from the series. Above pi/4 it is cos(y) / sin(y) with
// y = pi/2 - x, which keeps the series on its short interval. The designs use x = pi f / fs with f < fs / 4, so x < pi/4.
// Accuracy: relative error below 2e-6 for float and below 1e-13 for double over (0, 1.4]; see the wiki page.
template<std::floating_point T>
constexpr T Tangent(T x) {
	if (x < T(0)) {
		return -Tangent(-x);
	}

	constexpr T quarterPi = static_cast<T>(0.78539816339744830961566084581988L);
	constexpr T halfPi = static_cast<T>(1.5707963267948966192313216916397514L);

	if (x <= quarterPi) {
		return Detail::SineSeries(x) / Detail::CosineSeries(x);
	}

	T complement = halfPi - x;
	return Detail::CosineSeries(complement) / Detail::SineSeries(complement);
}


// e^x. The argument is split as x = k ln 2 + r with |r| <= ln 2 / 2; e^r is a Taylor series, and 2^k is exact. The split of ln 2
// is Cody-Waite: the high part has few enough bits that k times it is exact for the k used, and the low part carries the rest.
// Accuracy: relative error below 1e-6 for float and below 1e-14 for double over |x| <= 80; see the wiki page.
//
// Every argument has a defined result. A NaN returns NaN. An argument above ln(largest) returns +infinity: 128 ln 2 for float and
// 1024 ln 2 for double. An argument below ln(smallest normal) returns zero: -126 ln 2 for float and -1022 ln 2 for double, so the
// result is never subnormal. Between those limits the result is normal and k stays in the range the reduction handles: k times the
// high part of ln 2 is exact for |k| <= 128 (float) and <= 1024 (double), and the rounding of k times the low part grows with |k|
// but stays far below the accuracy above, which the tests check over the whole normal range.
template<std::floating_point T>
constexpr T Exponential(T x) {
	constexpr bool single = std::is_same_v<T, float>;
	constexpr T ln2High = single ? static_cast<T>(0.693145751953125L) : static_cast<T>(0.6931471803691238L);
	constexpr T ln2Low = single ? static_cast<T>(1.428606765330187e-6L) : static_cast<T>(1.9082149292705877e-10L);
	constexpr T inverseLn2 = static_cast<T>(1.44269504088896340736L);
	constexpr int terms = single ? 10 : 14;
	constexpr T overflowArgument = single ? static_cast<T>(88.72283911167300L) : static_cast<T>(709.78271289338397L);
	constexpr T underflowArgument = single ? static_cast<T>(-87.33654475055310L) : static_cast<T>(-708.39641853226408L);

	if (x > overflowArgument) {
		return std::numeric_limits<T>::infinity();
	}
	if (x < underflowArgument) {
		return T(0);
	}
	// Inside the limits x is a number. NaN compares false with everything, so it falls through and is returned as it is.
	if (x != x) {
		return x;
	}

	T rounding = x < T(0) ? T(-0.5) : T(0.5);
	int k = static_cast<int>(x * inverseLn2 + rounding);
	T reduced = (x - static_cast<T>(k) * ln2High) - static_cast<T>(k) * ln2Low;

	T sum = T(1);
	for (int n = terms; n >= 1; --n) {
		sum = T(1) + reduced * sum / static_cast<T>(n);
	}

	// 2^k is 2 * 2^(k - 1), so the power is at most 2^127 for float and 2^1023 for double, and the factor 2 folds into the sum.
	// The product is exact unless the result overflows (k = 128 for float would not be a finite power). At the lowest k (-126 for
	// float, -1022 for double) the power 2^(k - 1) is subnormal; the result is still normal, but an FPU in flush-to-zero mode
	// returns 0 there, for x in [-126 ln 2, -125.5 ln 2) (float) and [-1022 ln 2, -1021.5 ln 2) (double).
	return (sum * T(2)) * Detail::PowerOfTwo<T>(k - 1);
}


}
