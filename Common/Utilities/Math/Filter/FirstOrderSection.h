#pragma once
#include <VHAL.h>
#include <Utilities/Math/Filter/Arithmetic.h>
#include <Utilities/Math/Filter/Discretize.h>
#include <Utilities/Math/NumberRange.h>
#include <algorithm>
#include <type_traits>


// A first-order section, y[n] = b0 x[n] + b1 x[n-1] - a1 y[n-1], with the coefficients of a Tustin (bilinear) design. It is the
// first-order filter that keeps the input history; LowPassFilter is the backward-Euler one-pole, which has no input history.
// A floating-point section keeps one sum (the transposed direct form II). An IQ section keeps the input and output history (the direct
// form I) and forms its three products in 64 bits: it rounds the sum once, ties toward +infinity, and carries the rounding remainder
// into the next sum, as the biquad does. The 64-bit sum does not overflow for coefficients within FilterArithmetic::CoefficientRawLimit of T,
// and the coefficient type must hold magnitudes up to 4 (FilterArithmetic::ProductSumFits).
template<RealType T>
requires RangeAtLeast<T, 20.0>
class FirstOrderSection {
private:
	static_assert(FilterArithmetic::ProductSumFits<T>(), "the coefficient type holds magnitudes up to 4 in the 64-bit sum bound");

	struct TransposedState {
		T w = T(0);
	};

	struct DirectState {
		T x1 = T(0);
		T y1 = T(0);
		int64 carry = 0;
	};

	using State = std::conditional_t<IQType<T>, DirectState, TransposedState>;

	Discretize::FirstOrderCoefficients<T> coefficients;
	State state;

public:
	// Applies the coefficients when each of them fits the type; otherwise they stay as they were and the status says so.
	ResultStatus Set(const Discretize::FirstOrderCoefficients<T>& value) {
		if (!FilterArithmetic::FitsCoefficient(value.b0) || !FilterArithmetic::FitsCoefficient(value.b1) || !FilterArithmetic::FitsCoefficient(value.a1)) {
			return ResultStatus::outOfRange;
		}
		coefficients = value;
		return ResultStatus::ok;
	}


	T Process(T input) {
		if constexpr (IQType<T>) {
			constexpr int shift = T::q;
			int64 sum = static_cast<int64>(input.raw) * coefficients.b0.raw + static_cast<int64>(state.x1.raw) * coefficients.b1.raw
				- static_cast<int64>(state.y1.raw) * coefficients.a1.raw + state.carry;
			T output = T::FromRaw(IQDetail::SaturateRaw(FilterArithmetic::RoundShift(sum, shift)));
			int64 remainder = sum - static_cast<int64>(output.raw) * (int64(1) << shift);
			int64 half = int64(1) << (shift - 1);
			state.carry = std::clamp(remainder, -half, half);
			state.x1 = input;
			state.y1 = output;
			return output;
		} else {
			T output = FilterArithmetic::Scale(input, coefficients.b0) + state.w;
			state.w = FilterArithmetic::Scale(input, coefficients.b1) - FilterArithmetic::Scale(output, coefficients.a1);
			return output;
		}
	}


	// Clears the history of the section. A NaN in the state would otherwise stay in it for the rest of the run.
	void Reset() {
		state = State{};
	}
};
