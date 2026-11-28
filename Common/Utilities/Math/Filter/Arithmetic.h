#pragma once
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Result/ResultStatus.h>
#include <concepts>
#include <limits>
#include <type_traits>


// The arithmetic that the filter sections share: the product of a signal and a coefficient, and the pairing of a signal type with
// its coefficient type. A floating-point signal takes a coefficient of its own type. An IQ signal takes a coefficient of any IQ type.
namespace FilterArithmetic {


template<typename T, typename Coefficient>
concept CoefficientOfSignal = (std::floating_point<T> && std::is_same_v<T, Coefficient>) || (IQType<T> && IQType<Coefficient>);


// The largest raw magnitude of an IQ coefficient of type C. The 64-bit sum of a section is bounded as follows. A raw input has magnitude at
// most 2^31, so one product of a raw input and a raw coefficient L has at most 2^31 L. A section sums five such products (three for the
// first-order section), and the carried remainder is at most 2^(C::q - 1). The sum is then at most 5 * 2^31 * L + 2^(C::q - 1), which is
// below 2^63 when L <= (2^63 - 2^(C::q - 1)) / (5 * 2^31). The integer quotient is that limit. It does not depend on C::q beyond the
// carry: the limit is 858993459 raw units, which is 6.4 for IQ<27>, 51.2 for IQ<24> and 819.2 for IQ<20>. The range of the type, 2^(31 - q)
// in value, is larger than the limit for every q, so the limit is the one that applies.
template<RealType C>
requires IQType<C>
constexpr int64 CoefficientRawLimit() {
	return (int64(0x7FFFFFFFFFFFFFFF) - (int64(1) << (C::q - 1))) / (int64(5) << 31);
}


// The largest magnitude of a coefficient of type C that fits: CoefficientRawLimit in value for an IQ type, the largest finite value for a
// floating-point type.
template<RealType C>
constexpr double CoefficientLimit() {
	if constexpr (IQType<C>) {
		return static_cast<double>(CoefficientRawLimit<C>()) / static_cast<double>(int64(1) << C::q);
	} else {
		return static_cast<double>(std::numeric_limits<C>::max());
	}
}


// Whether a section of coefficients of type C has the range its 64-bit sums need: a magnitude of at least 4 for the stable shapes with
// the peak gains the designs allow. A coefficient type whose limit is below 4 is refused at compile time.
template<RealType C>
constexpr bool ProductSumFits() {
	return CoefficientLimit<C>() >= 4.0;
}


// Whether a stored coefficient fits its type C: an IQ coefficient when its raw value is within CoefficientRawLimit, a floating-point
// coefficient when it is finite. A refused coefficient is not stored.
template<RealType C>
constexpr bool FitsCoefficient(C value) {
	if constexpr (IQType<C>) {
		return value.raw <= CoefficientRawLimit<C>() && value.raw >= -CoefficientRawLimit<C>();
	} else {
		return value - value == C(0);
	}
}


// value / 2^shift rounded to the nearest integer, a tie going toward +infinity, for shift >= 1. A value of raw units is divided by the
// scale of its format, so the rounding of the filters and of the duty windows is this one function.
constexpr int64 RoundShift(int64 value, int shift) {
	return (value + (int64(1) << (shift - 1))) >> shift;
}


// signal * coefficient, rounded to the signal type. For IQ signals with an IQ coefficient the product is formed in 64 bits, so the
// coefficient keeps all its bits, and it is rounded (ties toward +infinity) to the signal's format once.
template<RealType T, RealType Coefficient>
constexpr T Scale(T signal, Coefficient coefficient) {
	if constexpr (IQType<T> && IQType<Coefficient>) {
		int64 product = static_cast<int64>(signal.raw) * static_cast<int64>(coefficient.raw);
		int64 rounded = RoundShift(product, Coefficient::q);
		return T::FromRaw(IQDetail::SaturateRaw(rounded));
	} else {
		return signal * coefficient;
	}
}


}
