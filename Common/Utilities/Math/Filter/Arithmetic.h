#pragma once
#include <Utilities/Math/IQMath/IQ.h>
#include <concepts>
#include <type_traits>


// The arithmetic that the filter sections share: the product of a signal and a coefficient, and the pairing of a signal type with
// its coefficient type. A floating-point signal takes a coefficient of its own type. An IQ signal takes a coefficient of any IQ type.
namespace FilterArithmetic {


template<typename T, typename Coefficient>
concept CoefficientOfSignal = (std::floating_point<T> && std::is_same_v<T, Coefficient>) || (IQType<T> && IQType<Coefficient>);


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
