#pragma once
#include <VHAL.h>
#include <Utilities/Math/ConstexprMath.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/NumberRange.h>
#include <Utilities/Math/Filter/Arithmetic.h>
#include <Utilities/Math/Filter/Discretize.h>
#include <algorithm>
#include <type_traits>


// The shapes of a second-order section (biquad). Unset is the shape of a design before its shape is chosen.
enum class BiquadShape {
	Unset,
	LowPass,
	HighPass,
	BandPass,
	Notch,
	Peaking
};


// The coefficients of the direct form I section of an IQ type: H(z) = (b0 + b1 z^-1 + b2 z^-2) / (1 + a1 z^-1 + a2 z^-2).
template<RealType C>
struct BiquadCoefficients {
	C b0 = C(1);
	C b1 = C(0);
	C b2 = C(0);
	C a1 = C(0);
	C a2 = C(0);
};


// The coefficients of the linear trapezoidal state-variable section (Simper, Cytomic technical paper, 2013) of a floating-point type.
// With v1 the band-pass and v2 the low-pass state, the output is m0 x + m1 v1 + m2 v2.
template<RealType C>
struct SvfCoefficients {
	C a1 = C(0);
	C a2 = C(0);
	C a3 = C(0);
	C m0 = C(1);
	C m1 = C(0);
	C m2 = C(0);
};


namespace BiquadDetail {


// Refusals of a design. A call to one of them in a constant expression is the compile error that names the setting. At run time the
// call stops the program, as SystemAssert does.
inline void SampleHzNotSet() {
	System::Abort();
}


inline void CutoffHzOutOfRange() {
	System::Abort();
}


inline void QualityNotPositive() {
	System::Abort();
}


// The section that a type of signal uses: direct form I for IQ, the state-variable section for a floating-point type.
template<RealType T, RealType Coefficient>
using Section = std::conditional_t<IQType<T>, BiquadCoefficients<Coefficient>, SvfCoefficients<Coefficient>>;


// The state of the state-variable section: the two integrator states.
template<RealType T>
struct SvfState {
	T ic1 = T(0);
	T ic2 = T(0);
};


// The state of an IQ section: the input and output history, and the rounding remainder of the previous output (in the scale of the
// products, 2^-(T::q + Coefficient::q)), which the next sum takes back (first-order error feedback).
template<RealType T>
struct DirectState {
	T x1 = T(0);
	T x2 = T(0);
	T y1 = T(0);
	T y2 = T(0);
	int64 carry = 0;
};


template<RealType T>
using State = std::conditional_t<IQType<T>, DirectState<T>, SvfState<T>>;


// A value of the math type M, converted to the coefficient type. An IQ coefficient takes the nearest raw value of the M value, so a
// double constant keeps its bits.
template<RealType C, std::floating_point M>
constexpr C ToCoefficient(M value) {
	if constexpr (IQType<C>) {
		return C::FromRaw(IQDetail::RealToRaw(value * static_cast<M>(C::one)));
	} else {
		return static_cast<C>(value);
	}
}


// One sample through one section; the state is updated in place. A floating-point section is the linear trapezoidal state-variable
// filter. An IQ section forms its five products and the carried remainder in 64 bits, and rounds once (ties toward +infinity) to the
// signal's format. The 64-bit sum holds the products of signals up to 2^(T::q + 1) times coefficients up to 4 for the largest design.
template<RealType T, RealType Coefficient>
constexpr T Step(const Section<T, Coefficient>& coefficients, State<T>& state, T input) {
	if constexpr (IQType<T> && IQType<Coefficient>) {
		constexpr int shift = Coefficient::q;
		int64 sum = static_cast<int64>(input.raw) * coefficients.b0.raw
			+ static_cast<int64>(state.x1.raw) * coefficients.b1.raw
			+ static_cast<int64>(state.x2.raw) * coefficients.b2.raw
			- static_cast<int64>(state.y1.raw) * coefficients.a1.raw
			- static_cast<int64>(state.y2.raw) * coefficients.a2.raw
			+ state.carry;
		int64 rounded = (sum + (int64(1) << (shift - 1))) >> shift;
		T output = T::FromRaw(IQDetail::SaturateRaw(rounded));
		int64 remainder = sum - static_cast<int64>(output.raw) * (int64(1) << shift);
		int64 half = int64(1) << (shift - 1);
		state.carry = std::clamp(remainder, -half, half);
		state.x2 = state.x1;
		state.x1 = input;
		state.y2 = state.y1;
		state.y1 = output;
		return output;
	} else {
		T v3 = input - state.ic2;
		T v1 = coefficients.a1 * state.ic1 + coefficients.a2 * v3;
		T v2 = state.ic2 + coefficients.a2 * state.ic1 + coefficients.a3 * v3;
		state.ic1 = v1 + v1 - state.ic1;
		state.ic2 = v2 + v2 - state.ic2;
		return coefficients.m0 * input + coefficients.m1 * v1 + coefficients.m2 * v2;
	}
}


// The settings of a design. Every setting is held in double; a run-time design converts them to its setup type, and a constant design
// computes in double.
struct DesignValues {
	double cutoffHz = 0.0;
	double sampleHz = 0.0;
	double quality = 0.70710678118654752440;
	double gainDb = 0.0;
};


}


// The design of a biquad. Each shape is a type: a setter that the shape does not have is not declared, so GainDb exists only on
// Peaking. A design is a value. Coefficients() computes the section in the setup type (SetupReal<Coefficient>), which is the run-time
// path of a setter. ExactCoefficients() computes it in double; a FixedBiquad uses it, so a constant design costs nothing at run time.
//
// The IQ section (direct form I) takes its numerator from the denominator as stored in the coefficient type: 1 + a1 + a2 is formed as
// (a1 + 2) + (a2 - 1), which is exact in the integer raw values, so the DC gain of the stored section is exact for every shape here.
template<RealType T, RealType Coefficient = T, BiquadShape Shape = BiquadShape::Unset>
class BiquadDesign {
public:
	using SignalType = T;
	using CoefficientType = Coefficient;
	using Section = BiquadDetail::Section<T, Coefficient>;

private:
	BiquadDetail::DesignValues values;

public:
	constexpr BiquadDesign() = default;


	constexpr BiquadDesign<T, Coefficient, BiquadShape::LowPass> LowPass() const {
		return BiquadDesign<T, Coefficient, BiquadShape::LowPass>(values);
	}


	constexpr BiquadDesign<T, Coefficient, BiquadShape::HighPass> HighPass() const {
		return BiquadDesign<T, Coefficient, BiquadShape::HighPass>(values);
	}


	constexpr BiquadDesign<T, Coefficient, BiquadShape::BandPass> BandPass() const {
		return BiquadDesign<T, Coefficient, BiquadShape::BandPass>(values);
	}


	constexpr BiquadDesign<T, Coefficient, BiquadShape::Notch> Notch() const {
		return BiquadDesign<T, Coefficient, BiquadShape::Notch>(values);
	}


	constexpr BiquadDesign<T, Coefficient, BiquadShape::Peaking> Peaking() const {
		return BiquadDesign<T, Coefficient, BiquadShape::Peaking>(values);
	}


	constexpr BiquadDesign CutoffHz(double value) const {
		BiquadDetail::DesignValues next = values;
		next.cutoffHz = value;
		return BiquadDesign(next);
	}


	constexpr BiquadDesign SampleHz(double value) const {
		BiquadDetail::DesignValues next = values;
		next.sampleHz = value;
		return BiquadDesign(next);
	}


	// The quality factor Q. The default is 1 / sqrt(2), the Butterworth value.
	constexpr BiquadDesign Quality(double value) const {
		BiquadDetail::DesignValues next = values;
		next.quality = value;
		return BiquadDesign(next);
	}


	// The peak gain of a Peaking design in decibels, at the cut-off; 0 gives a flat section.
	constexpr BiquadDesign GainDb(double value) const requires (Shape == BiquadShape::Peaking) {
		BiquadDetail::DesignValues next = values;
		next.gainDb = value;
		return BiquadDesign(next);
	}


	// The section in the setup type of the coefficients: the run-time design.
	constexpr Section Coefficients() const requires (Shape != BiquadShape::Unset) {
		return Compute<SetupReal<Coefficient>>();
	}


	// The section in double: the constant design, for a FixedBiquad or a cascade.
	constexpr Section ExactCoefficients() const requires (Shape != BiquadShape::Unset) {
		return Compute<double>();
	}


private:
	constexpr explicit BiquadDesign(BiquadDetail::DesignValues initial) : values(initial) {}


	template<RealType OtherSignal, RealType OtherCoefficient, BiquadShape OtherShape>
	friend class BiquadDesign;


	template<std::floating_point M>
	constexpr Section Compute() const {
		if (values.sampleHz <= 0.0) {
			BiquadDetail::SampleHzNotSet();
		}
		if (values.cutoffHz <= 0.0 || values.cutoffHz >= values.sampleHz / 4.0) {
			BiquadDetail::CutoffHzOutOfRange();
		}
		if (values.quality <= 0.0) {
			BiquadDetail::QualityNotPositive();
		}

		M k = Discretize::Prewarp(static_cast<M>(values.cutoffHz), static_cast<M>(values.sampleHz));
		M inverseQ = M(1) / static_cast<M>(values.quality);
		M amplitude = M(1);
		if constexpr (Shape == BiquadShape::Peaking) {
			constexpr M ln10 = static_cast<M>(2.30258509299404568402L);
			amplitude = ConstexprMath::Exponential(static_cast<M>(values.gainDb) * ln10 / M(40));
		}

		if constexpr (IQType<T>) {
			return DirectForm<M>(k, inverseQ, amplitude);
		} else {
			return StateVariableForm<M>(k, inverseQ, amplitude);
		}
	}


	// The linear trapezoidal state-variable section. The damping is 1/Q, or 1/(A Q) for the peak, whose denominator is that of the
	// analogue prototype at the pre-warped frequency. The mixes are the prototype's numerator in v1 and v2.
	template<std::floating_point M>
	static constexpr SvfCoefficients<Coefficient> StateVariableForm(M g, M inverseQ, M amplitude) {
		M damping = inverseQ;
		M m0 = M(0);
		M m1 = M(0);
		M m2 = M(0);
		if constexpr (Shape == BiquadShape::Peaking) {
			damping = inverseQ / amplitude;
			m0 = M(1);
			m1 = damping * (amplitude * amplitude - M(1));
		} else if constexpr (Shape == BiquadShape::LowPass) {
			m2 = M(1);
		} else if constexpr (Shape == BiquadShape::HighPass) {
			m0 = M(1);
			m1 = -damping;
			m2 = M(-1);
		} else if constexpr (Shape == BiquadShape::BandPass) {
			m1 = damping;
		} else {
			m0 = M(1);
			m1 = -damping;
		}

		M a1 = M(1) / (M(1) + g * (g + damping));
		M a2 = g * a1;
		M a3 = g * a2;

		SvfCoefficients<Coefficient> result;
		result.a1 = BiquadDetail::ToCoefficient<Coefficient>(a1);
		result.a2 = BiquadDetail::ToCoefficient<Coefficient>(a2);
		result.a3 = BiquadDetail::ToCoefficient<Coefficient>(a3);
		result.m0 = BiquadDetail::ToCoefficient<Coefficient>(m0);
		result.m1 = BiquadDetail::ToCoefficient<Coefficient>(m1);
		result.m2 = BiquadDetail::ToCoefficient<Coefficient>(m2);
		return result;
	}


	// The direct form I section for an IQ coefficient type. With K = tan(pi fc / fs), the damping d is K / Q (K / (A Q) for the peak)
	// and n = 1 / (1 + d + K^2), the denominator is a1 = -2 + 2 n (2 K^2 + d) and a2 = 1 - 2 d n. The offsets from the constants are
	// formed directly, so no subtraction of two nearly equal values takes place, and each offset is rounded once to the coefficient
	// type. The stored a1 and a2 are then the constants plus those offsets, exact on the coefficient grid. The numerator is then derived
	// from the stored denominator, so the DC gain of the stored section is 1 (up to the rounding of the numerator).
	template<std::floating_point M>
	static constexpr BiquadCoefficients<Coefficient> DirectForm(M g, M inverseQ, M amplitude) {
		M kSquared = g * g;
		M kOverQ = g * inverseQ;
		M damping = kOverQ;
		if constexpr (Shape == BiquadShape::Peaking) {
			damping = kOverQ / amplitude;
		}
		M norm = M(1) / (M(1) + damping + kSquared);
		Coefficient offsetA1 = BiquadDetail::ToCoefficient<Coefficient>(M(2) * norm * (M(2) * kSquared + damping));
		Coefficient offsetA2 = BiquadDetail::ToCoefficient<Coefficient>(M(-2) * damping * norm);

		BiquadCoefficients<Coefficient> result;
		result.a1 = Coefficient(-2) + offsetA1;
		result.a2 = Coefficient(1) + offsetA2;
		if constexpr (Shape == BiquadShape::Peaking) {
			Coefficient dc = DenominatorAtDc(result.a1, result.a2);
			Coefficient sum = dc - result.a1;
			Coefficient difference = BiquadDetail::ToCoefficient<Coefficient>(M(2) * kOverQ * amplitude * norm);
			result.b0 = (sum + difference) / 2;
			result.b1 = result.a1;
			result.b2 = (sum - difference) / 2;
		} else {
			Coefficient dc = DenominatorAtDc(result.a1, result.a2);
			if constexpr (Shape == BiquadShape::LowPass) {
				result.b0 = dc / 4;
				result.b1 = result.b0 * 2;
				result.b2 = result.b0;
			} else if constexpr (Shape == BiquadShape::HighPass) {
				result.b0 = BiquadDetail::ToCoefficient<Coefficient>(norm);
				result.b1 = -(result.b0 * 2);
				result.b2 = result.b0;
			} else if constexpr (Shape == BiquadShape::BandPass) {
				result.b0 = BiquadDetail::ToCoefficient<Coefficient>(kOverQ * norm);
				result.b1 = Coefficient(0);
				result.b2 = -result.b0;
			} else {
				result.b1 = result.a1;
				result.b0 = (dc - result.a1) / 2;
				result.b2 = result.b0;
			}
		}
		return result;
	}


	// 1 + a1 + a2 of the stored coefficients, as (a1 + 2) + (a2 - 1). For IQ the stored a1 is -2 plus its offset and a2 is 1 plus its
	// offset, so both sums are exact integers and the result is the sum of the two stored offsets.
	static constexpr Coefficient DenominatorAtDc(Coefficient a1, Coefficient a2) {
		return (a1 + Coefficient(2)) + (a2 - Coefficient(1));
	}
};


// A second-order section with run-time coefficients. A floating-point section is the state-variable form (two states); an IQ section is
// direct form I with the input and output history and the carried remainder. The signal type of an IQ section holds magnitudes up to
// 20, the largest partial sum for |x| <= 1 and coefficients up to 4, and the coefficient type holds magnitudes up to 4.
template<RealType T, RealType Coefficient = T>
requires FilterArithmetic::CoefficientOfSignal<T, Coefficient> && RangeAtLeast<T, 20.0> && RangeAtLeast<Coefficient, 4.0>
class Biquad {
private:
	BiquadDetail::Section<T, Coefficient> coefficients;
	BiquadDetail::State<T> state;

public:
	void Set(const BiquadDetail::Section<T, Coefficient>& value) {
		coefficients = value;
	}


	T Process(T input) {
		return BiquadDetail::Step<T, Coefficient>(coefficients, state, input);
	}
};


// A section whose coefficients are constants of its type, computed by the compiler in double from the design function Make. The state
// is the only data of the object.
template<auto Make>
class FixedBiquad {
public:
	using Design = decltype(Make());
	using SignalType = typename Design::SignalType;
	using CoefficientType = typename Design::CoefficientType;

private:
	static_assert(FilterArithmetic::CoefficientOfSignal<SignalType, CoefficientType>, "the coefficients of a biquad are of its signal type");
	static_assert(RangeAtLeast<SignalType, 20.0>, "the signal type of a biquad holds magnitudes up to 20");
	static_assert(RangeAtLeast<CoefficientType, 4.0>, "the coefficient type of a biquad holds magnitudes up to 4");

	static constexpr BiquadDetail::Section<SignalType, CoefficientType> coefficients = Make().ExactCoefficients();

	BiquadDetail::State<SignalType> state;

public:
	SignalType Process(SignalType input) {
		return BiquadDetail::Step<SignalType, CoefficientType>(coefficients, state, input);
	}
};
