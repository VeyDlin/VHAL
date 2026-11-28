#pragma once
#include <VHAL.h>
#include <Utilities/Math/Filter/Biquad.h>
#include <array>
#include <cstddef>


// A cascade of second-order sections in series. The design builds the chain of constant sections for FixedBiquadCascade; BiquadCascade
// takes its sections at run time.
template<RealType T, RealType Coefficient = T, std::size_t Count = 0>
class CascadeDesign {
public:
	using SignalType = T;
	using CoefficientType = Coefficient;
	using Section = BiquadDetail::Section<T, Coefficient>;
	static constexpr std::size_t sectionCount = Count;

private:
	std::array<Section, Count> sections{};
	BiquadDetail::FitTrace<double> trace;

public:
	constexpr CascadeDesign() = default;


	// Appends a section, computed in double; the section count grows in the type. The first section that does not fit is in the trace.
	template<BiquadShape Shape>
	constexpr CascadeDesign<T, Coefficient, Count + 1> Add(BiquadDesign<T, Coefficient, Shape> section) const {
		std::array<Section, Count + 1> extended{};
		for (std::size_t index = 0; index < Count; ++index) {
			extended[index] = sections[index];
		}
		extended[Count] = section.ExactCoefficients();
		BiquadDetail::FitTrace<double> merged = trace.fits ? section.ExactTrace() : trace;
		return CascadeDesign<T, Coefficient, Count + 1>(extended, merged);
	}


	constexpr std::array<Section, Count> Coefficients() const {
		return sections;
	}


	constexpr BiquadDetail::FitTrace<double> Trace() const {
		return trace;
	}


private:
	constexpr explicit CascadeDesign(std::array<Section, Count> value, BiquadDetail::FitTrace<double> traceValue) : sections(value), trace(traceValue) {}


	template<RealType OtherSignal, RealType OtherCoefficient, std::size_t OtherCount>
	friend class CascadeDesign;
};


// A cascade with run-time sections. A section index out of range stops the program (SystemAssert). Set applies a section design when it
// fits and otherwise keeps the section it had.
template<RealType T, std::size_t Sections, RealType Coefficient = T>
requires (Sections > 0) && FilterArithmetic::CoefficientOfSignal<T, Coefficient> && RangeAtLeast<T, 20.0> && RangeAtLeast<Coefficient, 4.0>
class BiquadCascade {
	static_assert(FilterArithmetic::ProductSumFits<Coefficient>(), "the coefficient type holds magnitudes up to 4 in the 64-bit sum bound");

private:
	std::array<BiquadDetail::Section<T, Coefficient>, Sections> coefficients{};
	std::array<BiquadDetail::State<T>, Sections> states{};

public:
	template<BiquadShape Shape>
	ResultStatus Set(std::size_t index, const BiquadDesign<T, Coefficient, Shape>& design) {
		SystemAssert(index < Sections);
		if (!design.TryCoefficients(coefficients[index])) {
			return ResultStatus::outOfRange;
		}
		return ResultStatus::ok;
	}


	T Process(T input) {
		T value = input;
		for (std::size_t index = 0; index < Sections; ++index) {
			value = BiquadDetail::Step<T, Coefficient>(coefficients[index], states[index], value);
		}
		return value;
	}


	// Clears the history of every section.
	void Reset() {
		states.fill(BiquadDetail::State<T>{});
	}
};


// A cascade whose sections are constants of its type, computed by the compiler in double from the design function Make. The state is
// the only data of the object. A section whose coefficient does not fit the coefficient type is a compile error that names its shape
// and value.
template<auto Make>
class FixedBiquadCascade {
public:
	using Design = decltype(Make());
	using SignalType = typename Design::SignalType;
	using CoefficientType = typename Design::CoefficientType;

private:
	static_assert(Design::sectionCount > 0, "a cascade needs at least one section");
	static_assert(FilterArithmetic::CoefficientOfSignal<SignalType, CoefficientType>, "the coefficients of a biquad are of its signal type");
	static_assert(RangeAtLeast<SignalType, 20.0>, "the signal type of a biquad holds magnitudes up to 20");
	static_assert(RangeAtLeast<CoefficientType, 4.0>, "the coefficient type of a biquad holds magnitudes up to 4");
	static_assert(FilterArithmetic::ProductSumFits<CoefficientType>(), "the coefficient type holds magnitudes up to 4 in the 64-bit sum bound");

	static constexpr BiquadDetail::FitTrace<double> fit = Make().Trace();
	static_assert(BiquadDetail::FitCheck<fit.shape, fit.value, fit.fits>::fits);
	static constexpr std::array<BiquadDetail::Section<SignalType, CoefficientType>, Design::sectionCount> coefficients = Make().Coefficients();

	std::array<BiquadDetail::State<SignalType>, Design::sectionCount> states{};

public:
	SignalType Process(SignalType input) {
		SignalType value = input;
		for (std::size_t index = 0; index < Design::sectionCount; ++index) {
			value = BiquadDetail::Step<SignalType, CoefficientType>(coefficients[index], states[index], value);
		}
		return value;
	}


	// Clears the history of every section.
	void Reset() {
		states.fill(BiquadDetail::State<SignalType>{});
	}
};
