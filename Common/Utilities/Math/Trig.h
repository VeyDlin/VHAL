#pragma once
#include <Utilities/DataTypes.h>
#include <Utilities/Math/SquareRoot.h>
#include <cmath>
#include <concepts>
#include <limits>
#include <numbers>
#include <type_traits>


// Sine, cosine, two-argument arctangent, arcsine and arccosine, in radians, templated on std::floating_point.
//   - float: the forms of this header. They call no function of the C library and set no errno, so a program that uses them links
//     no libm state. The forms are the same on the host and on the target.
//   - double, and any other floating type: the C library (std::sin, std::cos, std::atan2, std::asin, std::acos).
//
// Sine and cosine (float). The argument is reduced by k pi/2 with a Cody-Waite split of pi/2 into three parts, so the reduced angle is
// in [-pi/4, pi/4] (plus a rounding of the last digit), and then a Taylor polynomial gives sin or cos. The error bound holds for
// |x| up to 2.5e4; the domain and the error beyond it are stated with the bounds below. Beyond about 1.6e6 the argument is clamped
// before the reduction: the result is in [-1, 1] but is not the sine of x. NaN and infinity give NaN.
//
// Atan2 (float). The special values of the C standard's Annex F come first. Otherwise t = min(|y|, |x|) / max(|y|, |x|) lies in [0, 1]
// and atan(t) is needed: for t above tan(pi/8) = sqrt2 - 1, atan(t) = pi/4 + atan((t - 1) / (t + 1)), which brings the argument into
// [-0.1716, 0]. The Taylor series of atan to t^19 then gives atan of an argument of magnitude at most tan(pi/8) = 0.41421: its omitted
// tail is below 0.41421^21 / 21 = 4.3e-10. The quadrant is added with the float value of pi, pi/2 or pi/4.
//
// Asin and Acos (float). With c = sqrt((1 - |x|)(1 + |x|)), asin(x) = sign(x) atan2(|x|, c) and acos(x) = atan2(c, x). The factor
// 1 - |x| is exact for |x| >= 1/2 (Sterbenz), so the root has no cancellation near the ends of [-1, 1]. |x| > 1 and NaN give NaN.
//
// Error bounds, absolute, in radians, against the exact value. u = 2^-24 is the rounding unit of float (half an ulp relative).
//   - Sine and cosine, |x| <= 2.5e4: 9.2e-8, stated as 9.5e-8. The worst path is the cosine polynomial, which an odd quadrant takes for
//     Sin and an even one for Cos. The stages, each at its largest rounding:
//       reduction, the split of pi/2: 1.5e-13 per unit of k, so 2.5e-9 for |k| <= 15916;
//       reduction, k times the last part (at most 2.6e-3, rounded by half an ulp): 1.6e-10;
//       reduction, the last subtraction, a rounding of the reduced angle to its half ulp, 2.98e-8 for angles of at least 0.5. The
//         products k halfPiHigh and k halfPiMiddle are exact for |k| < 16528 (k times 1015 has 24 bits). The first subtraction is
//         exact by Sterbenz; the second is exact too, since both operands are multiples of 2^-24 below 1. The last is the rounding.
//       reduction, total 3.2e-8 (3.16e-8).
//     Sine polynomial (the Taylor series to r^9, an even quadrant of Sin): the reduction error, at most 3.2e-8; the rounding of r^2,
//       2.98e-8 times |d sin / d r^2| <= 0.13: 3.9e-9; the cubic coefficient, 5.0e-9 off in float, times |r^3| <= 0.49: 2.4e-9; the
//       sum of the cubic's Horner step, half an ulp 7.5e-9 times |r^3|: 3.6e-9; the product r r^2, half an ulp 1.5e-8 times 0.17: 2.4e-9;
//       its product with the polynomial, half an ulp 3.7e-9: 3.7e-9; the higher terms and the tail r^11/11!, at most 2.3e-9; the final
//       sum, half an ulp 2.98e-8 for results in [0.5, 1): 2.98e-8. Total 8.0e-8.
//     Cosine polynomial (the Taylor series to r^10, an odd quadrant of Sin): the reduction error times |sin| <= 0.707: 2.3e-8; the
//       rounding of r^2, 2.98e-8 times |d cos / d r^2| <= 0.45: 1.34e-8; the sum c2 + r^2(...), of magnitude 0.47, half an ulp 1.49e-8
//       times r^2 <= 0.62: 9.2e-9; the product r^2(...), of magnitude 0.29, half an ulp 1.49e-8: 1.49e-8; the coefficients and the
//       tail: 2.1e-9; the final sum, half an ulp 2.98e-8 for results in [0.5, 1]: 2.98e-8. Total 9.2e-8.
//     Multiples of pi/2 with |k| <= 6400: the reduced angle is at most 5e-4, so its errors are the split (1e-9) and the final rounding
//     of a result in [0.5, 1] (2.98e-8): 3.1e-8.
//   - Sine and cosine beyond 2.5e4 (measured, not bounded; the wiki page states the measured values): the product k halfPiMiddle
//     is exact while k * 1015 < 2^24, that is |x| < 2.59e4. Above it the product rounds by half an ulp of k times 4.84e-4: 4.1e-7 on
//     [2.5e4, 2.6e4] (half an ulp of 8 is 4.8e-7), and about 2e-6 up to 1.3e5 (half an ulp of 40 is 1.9e-6). The product
//     k halfPiHigh = k 201 / 128 is exact while k * 201 < 2^24 (for odd k that is |x| < 1.31e5); beyond it it rounds by half an ulp
//     of x, 2^-7 at 1.3e5 and 2^-4 at 1.6e6, so the error reaches 1e-2 to 6e-2 rad. A phase that grows past 2.5e4 is kept wrapped
//     (in turns, or reduced each step), or the library's sine is used.
//   - Atan2: 5e-7. The sum of the stages, each at its worst (the largest path is the one with a quadrant pi - atan):
//       ratio t, one rounding:                                  u/2            = 3.0e-8
//       reduction (t - 1) / (t + 1), three roundings, |u| <= 0.1716:  0.52u    = 3.1e-8
//       float pi/4 (2.2e-8 off), final sum in [0.5, 1) (2.98e-8 half ulp):     = 5.2e-8
//       polynomial: coefficient and Horner roundings, about 1.5u, at most 2u  = 1.2e-7
//       float pi (8.7e-8 off), final subtraction in [2, 4) (1.19e-7 half ulp): = 2.1e-7
//     total 4.4e-7, rounded up to 5e-7. The other quadrants are smaller (pi/2 with a rounding in [1, 2): 1.0e-7).
//   - Asin and Acos: 6e-7. The atan2 bound of 5e-7 plus the error of c: its relative error is at most 2.5u (three roundings in
//     (1 - |x|)(1 + |x|), one in the root). With d atan2 / dc = -|x| (Asin) or x (Acos) and |x| c <= 1/2, the error is at most
//     1.25u = 7.5e-8, so the total is 5.75e-7.
// The Atan2, Asin and Acos bounds are checked against double over dense sweeps in TestTrig.cpp.


namespace TrigDetail {


// Largest argument that is reduced. Its quotient by pi/2 is about 1e6, which keeps the int32 conversion defined.
constexpr float maxArgument = 1.6e6f;

// pi/2 in three parts, then 2/pi for the quotient. The first part has 8 significant bits and the second 10, so
// k * first and k * second are exact for |k| below 2^14. The third is the rest of pi/2, rounded to float, and its product
// with k is below 1e-3.
constexpr float halfPiHigh = 1.5703125f;
constexpr float halfPiMiddle = 1015.0f / 2097152.0f;
constexpr float halfPiLow = -1.6292068e-7f;
constexpr float twoOverPi = 0.63661977236758134f;

// The float values of pi, pi/2 and pi/4 (the halves and quarter are exact), and tan(pi/8) = sqrt2 - 1.
constexpr float floatPi = std::numbers::pi_v<float>;
constexpr float floatHalfPi = std::numbers::pi_v<float> / 2.0f;
constexpr float floatQuarterPi = std::numbers::pi_v<float> / 4.0f;
constexpr float tanEighthPi = 0.41421356f;


struct ReducedAngle {
	float remainder;
	int32 quadrant;
};


// The nearest multiple k of pi/2 gives the remainder x - k pi/2 and the quadrant k mod 4. NaN and infinity have no
// nearest multiple: their remainder is NaN, which the polynomials carry to the result.
inline ReducedAngle ReduceHalfPi(float x) {
	if (x - x != 0.0f) {
		return ReducedAngle{x - x, 0};
	}

	float clamped = x;
	if (clamped > maxArgument) {
		clamped = maxArgument;
	}
	if (clamped < -maxArgument) {
		clamped = -maxArgument;
	}

	float scaled = clamped * twoOverPi;
	int32 k = static_cast<int32>(scaled + (scaled < 0.0f ? -0.5f : 0.5f));
	float kFloat = static_cast<float>(k);

	float remainder = clamped - kFloat * halfPiHigh;
	remainder = remainder - kFloat * halfPiMiddle;
	remainder = remainder - kFloat * halfPiLow;

	return ReducedAngle{remainder, k & 3};
}


// sin(r) for |r| <= pi/4: the Taylor series to r^9. The omitted term is below 2e-9.
inline float SinPolynomial(float r) {
	float r2 = r * r;
	return r + r * r2 * (-1.6666667e-1f + r2 * (8.3333333e-3f + r2 * (-1.9841270e-4f + r2 * 2.7557319e-6f)));
}


// cos(r) for |r| <= pi/4: the Taylor series to r^10. The omitted term is below 1e-10.
inline float CosPolynomial(float r) {
	float r2 = r * r;
	return 1.0f + r2 * (-5.0e-1f + r2 * (4.1666668e-2f + r2 * (-1.3888889e-3f + r2 * (2.4801587e-5f + r2 * -2.7557319e-7f))));
}


// sin of the angle at a quadrant with the given remainder. The odd quadrants use the cosine of the remainder.
inline float SineAtQuadrant(float remainder, int32 quadrant) {
	float value = (quadrant & 1) != 0 ? CosPolynomial(remainder) : SinPolynomial(remainder);
	return (quadrant & 2) != 0 ? -value : value;
}


// Sine and cosine of a float argument in radians, without the C library. The sine of +0 and -0 is the zero itself (Annex F): the
// polynomial gives +0 for -0, because r * r^2 is -0, the product with the negative cubic coefficient is +0, and -0 + +0 is +0.
inline float SinFloat(float x) {
	if (x == 0.0f) {
		return x;
	}
	ReducedAngle angle = ReduceHalfPi(x);
	return SineAtQuadrant(angle.remainder, angle.quadrant);
}


inline float CosFloat(float x) {
	ReducedAngle angle = ReduceHalfPi(x);
	return SineAtQuadrant(angle.remainder, (angle.quadrant + 1) & 3);
}


// atan(t) for |t| <= tan(pi/8): the Taylor series to t^19, evaluated by Horner in z = t^2. The coefficients are the reciprocals of the
// odd numbers with alternating signs, each rounded to float. The omitted tail is below 4.3e-10, see the header.
inline float ArctanSmall(float t) {
	float z = t * t;
	float q = -5.26315789e-2f;
	q = 5.88235294e-2f + z * q;
	q = -6.66666667e-2f + z * q;
	q = 7.69230769e-2f + z * q;
	q = -9.09090909e-2f + z * q;
	q = 1.11111111e-1f + z * q;
	q = -1.42857143e-1f + z * q;
	q = 2.0e-1f + z * q;
	q = -3.33333333e-1f + z * q;
	q = 1.0f + z * q;
	return t * q;
}


// atan(t) for t in [0, 1]: the identity atan(t) = pi/4 + atan((t - 1) / (t + 1)) for t above tan(pi/8).
inline float ArctanUnit(float t) {
	if (t <= tanEighthPi) {
		return ArctanSmall(t);
	}
	float reduced = (t - 1.0f) / (t + 1.0f);
	return floatQuarterPi + ArctanSmall(reduced);
}


// The magnitude with the sign of the given value: a negative zero or a negative number gives the negative magnitude.
inline float WithSignOf(float magnitude, float sign) {
	return std::signbit(sign) ? -magnitude : magnitude;
}


// atan2(y, x) of float, with the special values of the C standard's Annex F and no call to the C library.
inline float Atan2Float(float y, float x) {
	if (x != x || y != y) {
		return std::numeric_limits<float>::quiet_NaN();
	}

	if (y == 0.0f) {
		if (std::signbit(x)) {
			return WithSignOf(floatPi, y);
		}
		return y;
	}
	if (x == 0.0f) {
		return WithSignOf(floatHalfPi, y);
	}

	bool yInfinite = std::isinf(y);
	bool xInfinite = std::isinf(x);
	if (yInfinite && xInfinite) {
		float angle = x < 0.0f ? 3.0f * floatQuarterPi : floatQuarterPi;
		return WithSignOf(angle, y);
	}
	if (yInfinite) {
		return WithSignOf(floatHalfPi, y);
	}
	if (xInfinite) {
		return WithSignOf(x > 0.0f ? 0.0f : floatPi, y);
	}

	float absY = std::fabs(y);
	float absX = std::fabs(x);
	float angle = 0.0f;
	if (absY <= absX) {
		angle = ArctanUnit(absY / absX);
		if (x < 0.0f) {
			angle = floatPi - angle;
		}
	} else {
		float small = ArctanUnit(absX / absY);
		angle = x < 0.0f ? floatHalfPi + small : floatHalfPi - small;
	}
	return WithSignOf(angle, y);
}


// asin(x) of float for |x| <= 1, and NaN otherwise. The root c = sqrt((1 - |x|)(1 + |x|)) is the cosine of the angle.
inline float AsinFloat(float x) {
	float absX = std::fabs(x);
	if (!(absX <= 1.0f)) {
		return std::numeric_limits<float>::quiet_NaN();
	}
	float c = SquareRoot<float>((1.0f - absX) * (1.0f + absX));
	return WithSignOf(Atan2Float(absX, c), x);
}


// acos(x) of float for |x| <= 1, and NaN otherwise. The root c is the sine of the angle, which is in [0, pi].
inline float AcosFloat(float x) {
	float absX = std::fabs(x);
	if (!(absX <= 1.0f)) {
		return std::numeric_limits<float>::quiet_NaN();
	}
	float c = SquareRoot<float>((1.0f - absX) * (1.0f + absX));
	return Atan2Float(c, x);
}


}


// Sine of an argument in radians.
template<std::floating_point T>
inline T Sin(T radians) {
	if constexpr (std::is_same_v<T, float>) {
		return TrigDetail::SinFloat(radians);
	} else {
		return static_cast<T>(std::sin(radians));
	}
}


// Cosine of an argument in radians.
template<std::floating_point T>
inline T Cos(T radians) {
	if constexpr (std::is_same_v<T, float>) {
		return TrigDetail::CosFloat(radians);
	} else {
		return static_cast<T>(std::cos(radians));
	}
}


// The angle of the point (x, y) in (-pi, pi], in radians. The signs of the zeros select the branch as in C atan2.
template<std::floating_point T>
inline T Atan2(T y, T x) {
	if constexpr (std::is_same_v<T, float>) {
		return TrigDetail::Atan2Float(y, x);
	} else {
		return static_cast<T>(std::atan2(y, x));
	}
}


// The angle in [-pi/2, pi/2] whose sine is x. |x| > 1 gives NaN.
template<std::floating_point T>
inline T Asin(T x) {
	if constexpr (std::is_same_v<T, float>) {
		return TrigDetail::AsinFloat(x);
	} else {
		return static_cast<T>(std::asin(x));
	}
}


// The angle in [0, pi] whose cosine is x. |x| > 1 gives NaN.
template<std::floating_point T>
inline T Acos(T x) {
	if constexpr (std::is_same_v<T, float>) {
		return TrigDetail::AcosFloat(x);
	} else {
		return static_cast<T>(std::acos(x));
	}
}
