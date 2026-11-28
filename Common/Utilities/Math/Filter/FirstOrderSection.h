#pragma once
#include <VHAL.h>
#include <Utilities/Math/Filter/Arithmetic.h>
#include <Utilities/Math/Filter/Discretize.h>
#include <Utilities/Math/NumberRange.h>
#include <type_traits>


// A first-order section, y[n] = b0 x[n] + b1 x[n-1] - a1 y[n-1], with the coefficients of a Tustin (bilinear) design. It is the
// first-order filter that keeps the input history; LowPassFilter is the backward-Euler one-pole, which has no input history.
// A floating-point section keeps one sum (the transposed direct form II), an IQ section keeps the input and output history (the
// direct form I).
template<RealType T>
requires RangeAtLeast<T, 20.0>
class FirstOrderSection {
private:
	struct TransposedState {
		T w = T(0);
	};

	struct DirectState {
		T x1 = T(0);
		T y1 = T(0);
	};

	using State = std::conditional_t<IQType<T>, DirectState, TransposedState>;

	Discretize::FirstOrderCoefficients<T> coefficients;
	State state;

public:
	void Set(const Discretize::FirstOrderCoefficients<T>& value) {
		coefficients = value;
	}


	T Process(T input) {
		if constexpr (IQType<T>) {
			T output = FilterArithmetic::Scale(input, coefficients.b0) + FilterArithmetic::Scale(state.x1, coefficients.b1)
				- FilterArithmetic::Scale(state.y1, coefficients.a1);
			state.x1 = input;
			state.y1 = output;
			return output;
		} else {
			T output = FilterArithmetic::Scale(input, coefficients.b0) + state.w;
			state.w = FilterArithmetic::Scale(input, coefficients.b1) - FilterArithmetic::Scale(output, coefficients.a1);
			return output;
		}
	}
};
