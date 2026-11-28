#pragma once
#include <Utilities/Math/IQMath/IQ.h>
#include <concepts>
#include <type_traits>


// The arithmetic that the filter sections share: the product of a signal and a coefficient, and the pairing of a signal type with
// its coefficient type. A floating-point signal takes a coefficient of its own type. An IQ signal takes a coefficient of any IQ type.
namespace FilterArithmetic {


template<typename T, typename Coefficient>
concept CoefficientOfSignal = (std::floating_point<T> && std::is_same_v<T, Coefficient>) || (IQType<T> && IQType<Coefficient>);


// Whether a stored coefficient fits its type C: an IQ coefficient when its magnitude is at most 4 (the range of ProductSumFits), a
// floating-point coefficient when it is finite. A refused coefficient is not stored.
template<RealType C>
constexpr bool FitsCoefficient(C value) {
	if constexpr (IQType<C>) {
		return static_cast<int64>(value.raw) <= int64(4) * int64(C::one) && static_cast<int64>(value.raw) >= -int64(4) * int64(C::one);
	} else {
		return value - value == C(0);
	}
}




// The 64-bit sum of a section with IQ coefficients of type C cannot overflow for a raw input of any value of its signal type (|raw| up to
// 2^31) and coefficients of magnitude at most 4 (|raw| up to 4 * 2^C::q). A sum of five such products and the carried remainder (at most
// 2^(C::q - 1)) is below 5 * 2^31 * 4 * 2^C::q + 2^C::q, which is below 2^63 for C::q <= 27. The check is true for floating-point C.
template<typename C>
constexpr bool ProductSumFits() {
	if constexpr (IQType<C>) {
		return C::q <= 27;
	} else {
		return true;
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


// The result of a run-time setter of a section. A refused set leaves the coefficients of the section as they were.
enum class SectionStatus {
	Applied,
	CoefficientOutOfRange
};
