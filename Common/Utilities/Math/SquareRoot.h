#pragma once
#include <bit>
#include <concepts>
#include <cstdint>
#include <limits>
#include <type_traits>

#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__)
#include <cmath>
#endif


// The square root of a float or double without the library: std::sqrt sets errno for a negative input, and that pulls errno and
// the stdio state into an image. Dispatch, by the target:
//   - Arm with a single-precision FPU (__ARM_FP bit 2): float by vsqrt.f32; with a double FPU (bit 3): double by vsqrt.f64.
//   - RISC-V with the F (flen 32) or D (flen 64) extension: fsqrt.s and fsqrt.d.
//   - the host (x86): std::sqrt, which has no errno cost there.
//   - any other target (soft float, or a float with no FPU): the software form below.
// Every path returns NaN for a negative or NaN input, the input itself for zero (keeping its sign) and for infinity.
//
// The software form. A denormal is scaled by 2^(2k), an even power, so the exponent of the scaled value is what it is: the result
// is taken with the exponent halved. The mantissa m of an input in [1, 4) (an odd exponent gives [2, 4)) has the exponent of the
// input made even, so sqrt(input) = sqrt(m) 2^(e/2). sqrt(m) is found by four Newton steps y = (y + m / y) / 2 from y0 = (2 + m) / 3,
// which is exact at m = 1 and m = 4 and 5.8 % off at m = 2: the error is squared at each step (5.8 %, 1.6e-3, 1.3e-6, 8e-13,
// and the fourth step is below 2^-53 for double). The last step's roundings (the sum, the half and the division) are each at most
// half an ulp of a value near sqrt(m) in [1, 2], and Newton's averaging halves the division's share, so the result is within one
// ulp of the correctly rounded value. TestSquareRoot.cpp checks it against std::sqrt over a sweep of bit patterns and at the specials.
namespace SquareRootDetail {


template<std::floating_point T>
struct Format;


template<>
struct Format<float> {
	using Bits = std::uint32_t;
	static constexpr int mantissa = 23;
	static constexpr int bias = 127;
	static constexpr Bits exponentMask = 0xFFu;
	static constexpr Bits mantissaMask = (Bits(1) << 23) - 1u;
	// The denormal scale 2^(2k), k = 13: the smallest denormal times 2^26 is a normal number.
	static constexpr int halfShift = 13;
};


template<>
struct Format<double> {
	using Bits = std::uint64_t;
	static constexpr int mantissa = 52;
	static constexpr int bias = 1023;
	static constexpr Bits exponentMask = 0x7FFu;
	static constexpr Bits mantissaMask = (Bits(1) << 52) - 1u;
	// k = 27: the smallest denormal times 2^54 is a normal number.
	static constexpr int halfShift = 27;
};


// The power of two 2^e, e in the normal range of T.
template<std::floating_point T>
constexpr T PowerOfTwo(int e) {
	using F = Format<T>;
	return std::bit_cast<T>(static_cast<typename F::Bits>(e + F::bias) << F::mantissa);
}


// The software square root, see the header. T is float or double; the result is within one ulp of the correctly rounded root.
template<std::floating_point T>
constexpr T Software(T value) {
	using F = Format<T>;
	using Bits = typename F::Bits;

	if (value != value) {
		return value;
	}
	if (value < T(0)) {
		return std::numeric_limits<T>::quiet_NaN();
	}
	if (value == T(0) || value - value != T(0)) {
		return value;
	}

	int shift = 0;
	Bits bits = std::bit_cast<Bits>(value);
	if (((bits >> F::mantissa) & F::exponentMask) == 0) {
		value = value * PowerOfTwo<T>(2 * F::halfShift);
		bits = std::bit_cast<Bits>(value);
		shift = F::halfShift;
	}

	int exponent = static_cast<int>((bits >> F::mantissa) & F::exponentMask) - F::bias;
	int odd = exponent & 1;
	int halfExponent = (exponent - odd) / 2;
	Bits mantissa = bits & F::mantissaMask;
	T m = std::bit_cast<T>((static_cast<Bits>(F::bias + odd) << F::mantissa) | mantissa);

	T y = (T(2) + m) / T(3);
	for (int step = 0; step < 4; step++) {
		y = (y + (m / y)) * T(0.5);
	}
	return y * PowerOfTwo<T>(halfExponent - shift);
}


}


// The square root of a float or double: the hardware form where the target has one, and the software form otherwise. A constant
// evaluation takes the software form, since no instruction and no library call of the target runs at compile time; a run-time call takes
// the target's form.
template<std::floating_point T>
constexpr T SquareRoot(T value) {
	if (std::is_constant_evaluated()) {
		return SquareRootDetail::Software(value);
	}
#if defined(__arm__) && defined(__ARM_FP)
	if constexpr (std::is_same_v<T, float> && (__ARM_FP & 4)) {
		float result;
		asm("vsqrt.f32 %0, %1" : "=t"(result) : "t"(value));
		return result;
	}
	if constexpr (std::is_same_v<T, double> && (__ARM_FP & 8)) {
		double result;
		asm("vsqrt.f64 %P0, %P1" : "=w"(result) : "w"(value));
		return result;
	}
#endif
#if defined(__riscv) && defined(__riscv_flen)
	if constexpr (std::is_same_v<T, float> && __riscv_flen >= 32) {
		float result;
		asm("fsqrt.s %0, %1" : "=f"(result) : "f"(value));
		return result;
	}
	if constexpr (std::is_same_v<T, double> && __riscv_flen >= 64) {
		double result;
		asm("fsqrt.d %0, %1" : "=f"(result) : "f"(value));
		return result;
	}
#endif
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__)
	return static_cast<T>(std::sqrt(value));
#else
	return SquareRootDetail::Software(value);
#endif
}
