#pragma once
#include <VHAL.h>
#include <Utilities/Math/ConstexprMath.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/NumberRange.h>
#include <Utilities/Math/Filter/Arithmetic.h>
#include <Utilities/Math/Filter/Discretize.h>
#include <algorithm>
#include <limits>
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


// The first coefficient of a design that does not fit its coefficient type, with the shape of the design. fits stays true while every
// coefficient fits. The value is the one computed before the conversion, so a saturated value cannot hide a refusal.
// It is held in the arithmetic type M of the computation, so a run-time design (float) has no double code.
template<std::floating_point M>
struct FitTrace {
	bool fits = true;
	M value = M(0);
	BiquadShape shape = BiquadShape::Unset;
};


// Whether a coefficient of value fits the coefficient type C: an IQ coefficient fits when its raw value, rounded to nearest, is within
// FilterArithmetic::CoefficientRawLimit; a floating-point coefficient fits when it is finite. A NaN never fits. The rounding is the one
// the conversion applies, so a value that fits is stored within the limit.
template<RealType C, std::floating_point M>
constexpr bool CoefficientFits(M value) {
	if constexpr (IQType<C>) {
		if (!(value == value)) {
			return false;
		}
		int32 raw = IQDetail::RealToRaw(value * static_cast<M>(C::one));
		return raw <= FilterArithmetic::CoefficientRawLimit<C>() && raw >= -FilterArithmetic::CoefficientRawLimit<C>();
	} else {
		constexpr M largest = static_cast<M>(std::numeric_limits<C>::max());
		return value >= -largest && value <= largest;
	}
}


// A refused design, named in the diagnostic: the shape and the value are template arguments, so the instantiation shows them.
template<BiquadShape Shape, double Value, bool Fits>
struct FitCheck {
	static constexpr bool fits = Fits;
	static_assert(Fits, "a coefficient of this biquad does not fit its coefficient type (the instantiation names the shape and the value)");
};


// One sample through one section; the state is updated in place. A floating-point section is the linear trapezoidal state-variable
// filter. An IQ section forms its five products and the carried remainder in 64 bits, and rounds once (ties toward +infinity) to the
// signal's format. The 64-bit sum does not overflow for coefficients within FilterArithmetic::CoefficientRawLimit of their type (the derivation
// is in Arithmetic.h).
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
		T output = T::FromRaw(IQDetail::SaturateRaw(FilterArithmetic::RoundShift(sum, shift)));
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
// Peaking. A design is a value. Fits() computes the section in the setup type (SetupReal<Coefficient>) and tells whether every
// coefficient fits the coefficient type; the run-time setter of a section applies a design only when it fits. Coefficients() is the
// section in the setup type without that check, and ExactCoefficients() the section in double, which a FixedBiquad uses after
// ExactTrace() has passed, so a constant design costs nothing at run time.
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


	// Computes the section in the setup type when every coefficient fits the coefficient type, and returns true. A design that does not fit
	// returns false and leaves value unchanged. The section is computed once, so the run-time setter has one copy of the design code.
	constexpr bool TryCoefficients(Section& value) const requires (Shape != BiquadShape::Unset) {
		BiquadDetail::FitTrace<SetupReal<Coefficient>> trace;
		Section computed = Compute<SetupReal<Coefficient>>(trace);
		if (trace.fits) {
			value = computed;
		}
		return trace.fits;
	}


	// True when every coefficient of the run-time design fits the coefficient type.
	constexpr bool Fits() const requires (Shape != BiquadShape::Unset) {
		Section ignored;
		return TryCoefficients(ignored);
	}


	// The section in the setup type of the coefficients. The coefficients are not checked: call Fits first.
	constexpr Section Coefficients() const requires (Shape != BiquadShape::Unset) {
		BiquadDetail::FitTrace<SetupReal<Coefficient>> ignored;
		return Compute<SetupReal<Coefficient>>(ignored);
	}


	// The fit of the constant design, computed in double. A FixedBiquad refuses a design whose trace does not fit.
	constexpr BiquadDetail::FitTrace<double> ExactTrace() const requires (Shape != BiquadShape::Unset) {
		BiquadDetail::FitTrace<double> trace;
		Compute<double>(trace);
		return trace;
	}


	// The section in double: the constant design, for a FixedBiquad or a cascade.
	constexpr Section ExactCoefficients() const requires (Shape != BiquadShape::Unset) {
		BiquadDetail::FitTrace<double> ignored;
		return Compute<double>(ignored);
	}


private:
	constexpr explicit BiquadDesign(BiquadDetail::DesignValues initial) : values(initial) {}


	template<RealType OtherSignal, RealType OtherCoefficient, BiquadShape OtherShape>
	friend class BiquadDesign;


	// A coefficient of the design, converted to the coefficient type. A value that does not fit is recorded in the trace first.
	template<std::floating_point M>
	static constexpr Coefficient Store(M value, BiquadDetail::FitTrace<M>& trace) {
		if (trace.fits && !BiquadDetail::CoefficientFits<Coefficient>(value)) {
			trace.fits = false;
			trace.value = value;
			trace.shape = Shape;
		}
		return BiquadDetail::ToCoefficient<Coefficient>(value);
	}


	template<std::floating_point M>
	constexpr Section Compute(BiquadDetail::FitTrace<M>& trace) const {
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
			return DirectForm<M>(k, inverseQ, amplitude, trace);
		} else {
			return StateVariableForm<M>(k, inverseQ, amplitude, trace);
		}
	}


	// The linear trapezoidal state-variable section. The damping is 1/Q, or 1/(A Q) for the peak, whose denominator is that of the
	// analogue prototype at the pre-warped frequency. The mixes are the prototype's numerator in v1 and v2.
	template<std::floating_point M>
	static constexpr SvfCoefficients<Coefficient> StateVariableForm(M g, M inverseQ, M amplitude, BiquadDetail::FitTrace<M>& trace) {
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
		result.a1 = Store(a1, trace);
		result.a2 = Store(a2, trace);
		result.a3 = Store(a3, trace);
		result.m0 = Store(m0, trace);
		result.m1 = Store(m1, trace);
		result.m2 = Store(m2, trace);
		return result;
	}


	// The direct form I section for an IQ coefficient type. With K = tan(pi fc / fs), the damping d is K / Q (K / (A Q) for the peak)
	// and n = 1 / (1 + d + K^2), the denominator is a1 = -2 + 2 n (2 K^2 + d) and a2 = 1 - 2 d n. The offsets from the constants are
	// formed directly, so no subtraction of two nearly equal values takes place, and each offset is rounded once to the coefficient
	// type. The stored a1 and a2 are then the constants plus those offsets, exact on the coefficient grid. The numerator is then derived
	// from the stored denominator, so the DC gain of the stored section is 1 (up to the rounding of the numerator).
	template<std::floating_point M>
	static constexpr BiquadCoefficients<Coefficient> DirectForm(M g, M inverseQ, M amplitude, BiquadDetail::FitTrace<M>& trace) {
		M kSquared = g * g;
		M kOverQ = g * inverseQ;
		M damping = kOverQ;
		if constexpr (Shape == BiquadShape::Peaking) {
			damping = kOverQ / amplitude;
		}
		M norm = M(1) / (M(1) + damping + kSquared);
		Coefficient offsetA1 = Store(M(2) * norm * (M(2) * kSquared + damping), trace);
		Coefficient offsetA2 = Store(M(-2) * damping * norm, trace);

		BiquadCoefficients<Coefficient> result;
		result.a1 = Coefficient(-2) + offsetA1;
		result.a2 = Coefficient(1) + offsetA2;
		if constexpr (Shape == BiquadShape::Peaking) {
			Coefficient dc = DenominatorAtDc(result.a1, result.a2);
			Coefficient sum = dc - result.a1;
			Coefficient difference = Store(M(2) * kOverQ * amplitude * norm, trace);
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
				result.b0 = Store(norm, trace);
				result.b1 = -(result.b0 * 2);
				result.b2 = result.b0;
			} else if constexpr (Shape == BiquadShape::BandPass) {
				result.b0 = Store(kOverQ * norm, trace);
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
// direct form I with the input and output history and the carried remainder. The signal type holds magnitudes up to 20, so a section
// of a Q up to 20 keeps its resonance for an input of magnitude 1. The coefficient type must hold magnitudes up to 4, which is the range
// the ProductSumFits check requires; the fit of each coefficient is CoefficientFits, bounded by FilterArithmetic::CoefficientRawLimit.
template<RealType T, RealType Coefficient = T>
requires FilterArithmetic::CoefficientOfSignal<T, Coefficient> && RangeAtLeast<T, 20.0> && RangeAtLeast<Coefficient, 4.0>
class Biquad {
	static_assert(FilterArithmetic::ProductSumFits<Coefficient>(), "the coefficient type holds magnitudes up to 4 in the 64-bit sum bound");

private:
	BiquadDetail::Section<T, Coefficient> coefficients;
	BiquadDetail::State<T> state;

public:
	// Applies the design when every coefficient fits; otherwise the coefficients stay as they were and the status says so.
	template<BiquadShape Shape>
	ResultStatus Set(const BiquadDesign<T, Coefficient, Shape>& design) {
		if (!design.TryCoefficients(coefficients)) {
			return ResultStatus::outOfRange;
		}
		return ResultStatus::ok;
	}


	T Process(T input) {
		return BiquadDetail::Step<T, Coefficient>(coefficients, state, input);
	}


	// Clears the history of the section. A NaN in the state would otherwise stay in it for the rest of the run.
	void Reset() {
		state = BiquadDetail::State<T>{};
	}
};


// A section whose coefficients are constants of its type, computed by the compiler in double from the design function Make. The state
// is the only data of the object. A design whose coefficient does not fit the coefficient type is a compile error that names its shape
// and value.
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
	static_assert(FilterArithmetic::ProductSumFits<CoefficientType>(), "the coefficient type holds magnitudes up to 4 in the 64-bit sum bound");

	static constexpr BiquadDetail::FitTrace<double> fit = Make().ExactTrace();
	static_assert(BiquadDetail::FitCheck<fit.shape, fit.value, fit.fits>::fits);
	static constexpr BiquadDetail::Section<SignalType, CoefficientType> coefficients = Make().ExactCoefficients();

	BiquadDetail::State<SignalType> state;

public:
	SignalType Process(SignalType input) {
		return BiquadDetail::Step<SignalType, CoefficientType>(coefficients, state, input);
	}


	// Clears the history of the section.
	void Reset() {
		state = BiquadDetail::State<SignalType>{};
	}
};
