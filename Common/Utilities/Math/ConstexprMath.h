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


// ln(x). The argument is scaled by an exact power of two into the mantissa range [1/sqrt(2), sqrt(2)), where
// ln(m) = 2 atanh((m - 1) / (m + 1)) and the series of atanh sums the odd powers of z = (m - 1) / (m + 1). The range is centred on
// one, so the logarithm of a value near one does not cancel against the exponent term. Twelve terms cover |z| <= 0.172 to below the
// rounding of float and twenty terms to below the rounding of double. The scaling is exact, so the result is the logarithm of the
// original argument with the series' rounding and the one multiplication of the exponent by ln 2. A subnormal argument is
// multiplied up by twos, so it is never divided and never loses a bit before the series.
//
// Every argument has a defined result: a NaN returns NaN, a negative argument returns NaN, and zero returns -infinity.
// A positive infinity returns +infinity.
//
// Accuracy: relative error below 1e-6 for float and below 1e-14 for double over every positive finite argument; see the wiki page.
template<std::floating_point T>
constexpr T Logarithm(T x) {
	constexpr T infinity = std::numeric_limits<T>::infinity();
	constexpr T ln2 = static_cast<T>(0.69314718055994530941723212145818L);
	constexpr bool single = std::is_same_v<T, float>;
	constexpr int terms = single ? 12 : 20;

	if (x != x) {
		return x;
	}
	if (x == infinity) {
		return infinity;
	}
	if (x < T(0)) {
		return std::numeric_limits<T>::quiet_NaN();
	}
	if (x == T(0)) {
		return -infinity;
	}

	constexpr T sqrtHalf = static_cast<T>(0.70710678118654752440084436210485L);
	constexpr T sqrtTwo = static_cast<T>(1.4142135623730950488016887242097L);

	int exponent = 0;
	T mantissa = x;
	while (mantissa >= sqrtTwo) {
		mantissa /= T(2);
		exponent++;
	}
	while (mantissa < sqrtHalf) {
		mantissa *= T(2);
		exponent--;
	}

	T z = (mantissa - T(1)) / (mantissa + T(1));
	T zSquared = z * z;
	T sum = T(0);
	for (int n = terms; n >= 1; --n) {
		sum = T(1) / static_cast<T>(2 * n - 1) + zSquared * sum;
	}

	return T(2) * z * sum + static_cast<T>(exponent) * ln2;
}


// The cube root of x. The magnitude is scaled by exact powers of 8 into [1, 8), where Newton's iteration g = (2g + m / g^2) / 3
// converges from 1 within 24 steps to the rounding of the type, and the power of 2 is applied after the root. A zero returns zero,
// a negative x returns the negative root, and a NaN or an infinity is returned unchanged.
//
// Accuracy: relative error below 1e-6 for float and below 1e-14 for double; the tests check the extremes and the wiki page states
// the measured bounds.
template<std::floating_point T>
constexpr T CubeRoot(T x) {
	constexpr T infinity = std::numeric_limits<T>::infinity();
	if (x != x || x == infinity || x == -infinity || x == T(0)) {
		return x;
	}

	bool negative = x < T(0);
	T magnitude = negative ? -x : x;
	int scale = 0;
	while (magnitude >= T(8)) {
		magnitude /= T(8);
		scale++;
	}
	while (magnitude < T(1)) {
		magnitude *= T(8);
		scale--;
	}

	T guess = T(1);
	for (int step = 0; step < 24; ++step) {
		guess = (T(2) * guess + magnitude / (guess * guess)) / T(3);
	}

	for (; scale > 0; --scale) {
		guess *= T(2);
	}
	for (; scale < 0; ++scale) {
		guess /= T(2);
	}
	return negative ? -guess : guess;
}


// e^x - 1, accurate for small x (where e^x - 1 would lose its digits). For |x| <= 1/2 it is x times the series
// (e^x - 1) / x = sum of x^n / (n + 1)!, summed by Horner's rule; above that it is Exponential(x) - 1, which has no cancellation.
// Accuracy (derived in the wiki page): the series is cut after x^14, a truncation of at most x^15 / 16! <= 1e-17 relative to x for
// |x| <= 1/2, so the relative error is the rounding of the type (a few ulp). Above 1/2 the error is that of Exponential, 1e-14 for
// double and 1e-6 for float, relative to e^x; there e^x - 1 is at least 0.39 in magnitude (at x = -1/2), so the error relative to it is
// of the same size.
template<std::floating_point T>
constexpr T Expm1(T x) {
	if (x > T(0.5) || x < T(-0.5)) {
		return Exponential(x) - T(1);
	}
	T sum = T(1);
	for (int n = 14; n >= 1; --n) {
		sum = T(1) + x * sum / static_cast<T>(n + 1);
	}
	return x * sum;
}


// sin(x) and cos(x) for any finite x (with |x| below 2^20, so the quadrant fits an int). The argument is reduced to r = x - k pi / 2 with
// |r| <= pi / 4 and the quadrant k mod 4 picks the series of SineSeries and CosineSeries. The error: the series are below the rounding
// of the type on |r| <= pi / 4, the reduction subtracts k times pi / 2 rounded to the type, an error of k times half an ulp of pi / 2,
// so for |x| <= 2 pi (k at most 4) the absolute error is at most 4 half ulps of pi / 2 (4.4e-16) plus the series' rounding (about 3e-16):
// below 1e-15 for double. The error grows with |x|: the reduction's error is k times half an ulp of pi / 2, about 7e-17 |x| for double,
// so it is 1e-10 at |x| = 1e6 and the bound above holds only for |x| <= 2 pi.
template<std::floating_point T>
constexpr T Sine(T x) {
	constexpr T halfPi = static_cast<T>(1.5707963267948966192313216916397514L);
	int k = static_cast<int>(x / halfPi + (x < T(0) ? T(-0.5) : T(0.5)));
	T r = x - static_cast<T>(k) * halfPi;
	int quadrant = ((k % 4) + 4) % 4;
	switch (quadrant) {
		case 0:
			return Detail::SineSeries(r);
		case 1:
			return Detail::CosineSeries(r);
		case 2:
			return -Detail::SineSeries(r);
		default:
			return -Detail::CosineSeries(r);
	}
}


// cos(x) for any finite x with |x| below 2^20; the same reduction as Sine.
template<std::floating_point T>
constexpr T Cosine(T x) {
	constexpr T halfPi = static_cast<T>(1.5707963267948966192313216916397514L);
	int k = static_cast<int>(x / halfPi + (x < T(0) ? T(-0.5) : T(0.5)));
	T r = x - static_cast<T>(k) * halfPi;
	int quadrant = ((k % 4) + 4) % 4;
	switch (quadrant) {
		case 0:
			return Detail::CosineSeries(r);
		case 1:
			return -Detail::SineSeries(r);
		case 2:
			return -Detail::CosineSeries(r);
		default:
			return Detail::SineSeries(r);
	}
}


// The square root of a finite x >= 0. The argument is scaled by exact powers of 4 into the mantissa range [1/4, 4), whose root is
// 2 powers of 2 of the scale (sqrt(4) = 2 exactly), and Newton's iteration g = (g + m / g) / 2 from g = 1 converges on it within 8 steps
// to the rounding of the type. Every positive finite x is scaled, including the subnormal ones (the scaling multiplies by 4 exactly
// until the mantissa is in range, and a subnormal x is multiplied up, not divided, so it is never rounded before the root). A zero or
// negative x gives zero. The result for the extremes is tested in TestConstexprMath.cpp.
template<std::floating_point T>
constexpr T SquareRoot(T x) {
	if (x <= T(0)) {
		return T(0);
	}
	T mantissa = x;
	T scale = T(1);
	while (mantissa >= T(4)) {
		mantissa /= T(4);
		scale *= T(2);
	}
	while (mantissa < T(0.25)) {
		mantissa *= T(4);
		scale /= T(2);
	}
	T guess = T(1);
	for (int step = 0; step < 16; ++step) {
		guess = (guess + mantissa / guess) / T(2);
	}
	return guess * scale;
}


// The arctangent for any x. For |x| above 1 it is pi/2 - atan(1/x). For 0 <= x <= 1 it halves the angle twice with the half-angle
// identity atan(x) = 2 atan(x / (1 + sqrt(1 + x^2))): the first gives y <= tan(pi/8) = 0.4142, the second y <= tan(pi/16) = 0.1989,
// and atan(x) = 4 atan(y). The series atan(y) = y sum (-y^2)^n / (2n + 1) is cut after n = 11: with s = y^2 <= 0.0396 the
// truncation is below s^12 times the first omitted term's coefficient, under 1e-17. The error, derived in the wiki page: each sqrt is
// within an ulp, which moves the result by about one ulp of atan(x) per reduction, so the absolute error is below 1e-15 for double.
template<std::floating_point T>
constexpr T Arctangent(T x) {
	constexpr T halfPi = static_cast<T>(1.5707963267948966192313216916397514L);
	if (x < T(0)) {
		return -Arctangent(-x);
	}
	if (x > T(1)) {
		return halfPi - Arctangent(T(1) / x);
	}
	T y = x / (T(1) + SquareRoot(T(1) + x * x));
	y = y / (T(1) + SquareRoot(T(1) + y * y));
	T s = y * y;
	T series = T(1) / static_cast<T>(23);
	for (int n = 11; n >= 1; --n) {
		series = T(1) / static_cast<T>(2 * n - 1) - s * series;
	}
	return T(4) * y * series;
}


// The angle of the point (x, y): atan2(y, x) in (-pi, pi], from Arctangent. A zero x takes the half-turn angles of the axis, and an
// x below zero adds or subtracts pi, by the sign of y (the branch cut is at the negative x axis, as for std::atan2).
template<std::floating_point T>
constexpr T Arctangent2(T y, T x) {
	constexpr T pi = static_cast<T>(3.1415926535897932384626433832795029L);
	constexpr T halfPi = static_cast<T>(1.5707963267948966192313216916397514L);
	if (x > T(0)) {
		return Arctangent(y / x);
	}
	if (x < T(0)) {
		return y < T(0) ? Arctangent(y / x) - pi : Arctangent(y / x) + pi;
	}
	if (y > T(0)) {
		return halfPi;
	}
	if (y < T(0)) {
		return -halfPi;
	}
	return T(0);
}


}
