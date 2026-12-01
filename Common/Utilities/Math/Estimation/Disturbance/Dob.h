#pragma once
#include <Utilities/CompileTime/OptionalStage.h>
#include <Utilities/CompileTime/Require.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Math/Estimation/Builder.h>
#include <Utilities/Math/Setters.h>
#include <Utilities/Result/ResultStatus.h>
#include <bit>
#include <cmath>
#include <concepts>
#include <cstdint>
#include <limits>
#include <type_traits>


// A disturbance observer for a first-order nominal plant, y' = -a y + b (u + d), where u is the input, y the output and d the disturbance
// in the units of u. The estimate is the disturbance filtered by the low-pass Q(s) = g / (s + g), with g = 1 / tq of unit DC gain:
//
//     d_hat = Q(s) [ (s + a) y / b - u ]
//
// The term (s + a) y / b - u is the disturbance itself when the plant is the nominal model, because (y' + a y) / b - u = d. The derivative
// is taken from the sampled output: with the sampling period Ts and the previous sample (the previous output and input are stored),
//
//     w_k = ((y_k - y_k-1) / Ts + a y_k-1) / b - u_k-1      (equal to d_k-1 for the Euler plant of the nominal model)
//     q_k = r q_k-1 + (1 - r) w_k,    r = 1 / (1 + c),  c = Ts / tq
//
// The second order filter applies the same first-order stage twice. The filter is the backward Euler form of the low-pass, so it is
// stable for any tq above Ts. The estimate returned at tick k is the disturbance of tick k-1: the difference needs the previous sample.
// The sampling period must be at most the time constant, which the builder and the setter refuse.
//
// The per-tick cost is five multiplies and four adds for the first order, and two multiplies and one add more for the second. There is no
// division, no exp and no libm call in the tick: the division by b and the rate are constants of the configuration, and the coefficients
// r and 1 - r are computed when the time constant is set.
//
// Noise. The difference amplifies the output's noise by 1 / (Ts b) before the filter. The filter's bandwidth is therefore limited by the
// noise of the measurement; this is the velocity-measurement constraint of the source below, Section II.
//
// Source. The structure of the observer is Sariyildiz and Ohnishi, "A Guide to Design Disturbance Observer based Motion Control Systems",
// arXiv:2105.00615 (2021), Section II and Fig. 1(a): the low-pass Q(s) = g / (s + g) with g the cut-off frequency of
// the observer, and the inverse nominal model applied to the output. The guide gives no equation number for the estimate; the discrete
// form above is derived here from the nominal model. Its reference list gives the origins: Ohnishi, Ohnishi, Miyachi, "Torque-speed
// regulation of DC-motor based on load torque estimation method", IPEC-Tokyo (1983), pp. 1209-1218, and Ohnishi, Shibata, Murakami,
// IEEE/ASME Transactions on Mechatronics 1(1), pp. 56-67 (1996). Neither of those two was read; they are cited as the guide lists them.
namespace Estimation {


// An input gain whose reciprocal is finite: a magnitude from the smallest normal number up to the largest finite one. Below it, 1 / b
// overflows (a denormal b has a reciprocal above the largest number), and the estimate would be infinite. Above it, 1 / b is zero, and the
// estimate would stay at zero with no error. Zero and NaN are not accepted either.
template<std::floating_point T>
constexpr bool DobInputGainFits(T value) {
	const T magnitude = std::abs(value);
	return magnitude >= std::numeric_limits<T>::min() && magnitude <= std::numeric_limits<T>::max();
}


// The configuration of a disturbance observer. The number type is a floating type. The Q order is 1 or 2; the second-order stage exists
// in the observer only when the order is 2.
template<std::floating_point T>
struct DobBuilder {
	using Type = T;

	T gain = T(0);
	T inputGain = T(0);
	T timeConstant = T(0);
	uint32 order = 1;
	uint32 hertz = 0;

	// The nominal model y' = -a y + b (u + d): the output gain a and the input gain b.
	constexpr DobBuilder<T> Nominal(T outputGain, T inputGainValue) const {
		return DobBuilder<T>{ outputGain, inputGainValue, timeConstant, order, hertz };
	}


	// The time constant of the Q filter in seconds, and its order (1 or 2).
	constexpr DobBuilder<T> QFilter(T tauSeconds, uint32 filterOrder = 1) const {
		return DobBuilder<T>{ gain, inputGain, tauSeconds, filterOrder, hertz };
	}


	// The rate of the observer in hertz; the sampling period is its inverse.
	constexpr DobBuilder<T> FixedRate(uint32 rate) const {
		return DobBuilder<T>{ gain, inputGain, timeConstant, order, rate };
	}


	// The rules between the modules, checked on the finished builder.
	constexpr void Check() const {
		Require<"DOB: Nominal(a, b) is required, with the input gain b of at least the smallest normal number in magnitude">(
			DobInputGainFits<T>(inputGain));
		Require<"DOB: the output gain a must be finite">(gain > -std::numeric_limits<T>::infinity() && gain < std::numeric_limits<T>::infinity());
		Require<"DOB: QFilter(tq) is required, with a time constant above zero">(timeConstant > T(0));
		Require<"DOB: the time constant must be finite">(timeConstant < std::numeric_limits<T>::infinity());
		Require<"DOB: the Q filter order is 1 or 2">(order == 1 || order == 2);
		Require<"DOB: FixedRate(hz) is required, with a rate above zero">(hertz > 0);
		Require<"DOB: the Q time constant must be at least the sampling period">(timeConstant * static_cast<T>(hertz) >= T(1));
	}
};


namespace DobDetail {


// Whether a float or double is a finite number: its exponent bits are not all ones, which is an infinity or a NaN. The bits are read as an
// integer, so the test makes no floating-point library call on the path of the filter.
template<typename T>
requires (std::same_as<T, float> || std::same_as<T, double>)
constexpr bool IsFiniteValue(T value) {
	using Bits = std::conditional_t<std::same_as<T, float>, std::uint32_t, std::uint64_t>;
	constexpr Bits exponent = static_cast<Bits>(std::same_as<T, float> ? 0x7F800000ull : 0x7FF0000000000000ull);
	return (std::bit_cast<Bits>(value) & exponent) != exponent;
}


// The state of the second-order stage: a value only when the order is 2.
template<typename Type>
struct Stage {
	Type value = Type(0);
};


}


// A disturbance observer whose configuration is the builder returned by Make: Dob<+[] { return DobBuilder<float>().Nominal(10.0f,
// 100.0f).QFilter(0.001f).FixedRate(10000); }>. Update takes the output and the input applied at this tick, and returns the estimate.
template<auto (*Make)()>
class Dob {
	using Config = decltype(Make());
	using Type = typename Config::Type;

	static constexpr Config config = Checked(Make());
	static constexpr bool secondOrder = config.order == 2;
	static constexpr Type rate = static_cast<Type>(config.hertz);
	static constexpr Type period = Type(1) / rate;

	Type gain = static_cast<Type>(config.gain);
	Type inputGain = static_cast<Type>(config.inputGain);
	Type inverseInputGain = Type(1) / static_cast<Type>(config.inputGain);
	Type timeConstant = static_cast<Type>(config.timeConstant);
	Type keep = Type(0);
	Type add = Type(0);
	Type previousOutput = Type(0);
	Type previousCommand = Type(0);
	Type first = Type(0);

	[[no_unique_address]] OptionalStage<secondOrder, DobDetail::Stage<Type>> second;


public:
	Dob() {
		SetCoefficients();
	}


	// One tick: the output y and the input u applied at this tick. Returns the disturbance estimate, in the units of the input, for the
	// tick before. The state starts at rest (zero output and zero input); Reset clears it. A tick whose disturbance or command is not a
	// finite number (an output step too large for the type, at this rate, or a command that is NaN or infinite) is skipped: the state and
	// the previous samples keep their values, and the held estimate, the last finite one returned, is returned again. A NaN would carry
	// into a control law that feeds the estimate forward, and a command stored as the previous sample would hold the observer for good.
	Type Update(Type output, Type command) {
		const Type derivative = (output - previousOutput) * rate;
		const Type disturbance = (derivative + gain * previousOutput) * inverseInputGain - previousCommand;
		if (!DobDetail::IsFiniteValue(disturbance) || !DobDetail::IsFiniteValue(command)) {
			return Held();
		}

		first = keep * first + add * disturbance;
		Type estimate = first;
		if constexpr (secondOrder) {
			second.value = keep * second.value + add * first;
			estimate = second.value;
		}
		previousOutput = output;
		previousCommand = command;
		return estimate;
	}


	// Clears the filter states and the previous sample.
	void Reset() {
		previousOutput = Type(0);
		previousCommand = Type(0);
		first = Type(0);
		if constexpr (secondOrder) {
			second.value = Type(0);
		}
	}


	// The output gain a of the nominal model, and the input gain b.
	Type Gain() const {
		return gain;
	}


	Type InputGain() const {
		return inputGain;
	}


	// The time constant of the Q filter in seconds.
	Type TimeConstant() const {
		return timeConstant;
	}


	// Sets the nominal model. A value that is not a number is refused with outOfRange; an input gain of zero is refused with
	// invalidParameter, and an input gain whose reciprocal overflows (a magnitude below the smallest normal number) with outOfRange.
	// A refused value keeps the old model.
	template<std::floating_point F>
	ResultStatus SetNominal(F outputGain, F inputGainValue) {
		if (!Setters::ValueFits<Type>(outputGain) || !Setters::ValueFits<Type>(inputGainValue)) {
			return ResultStatus::outOfRange;
		}
		const Type inputGainNow = static_cast<Type>(inputGainValue);
		if (inputGainNow == Type(0)) {
			return ResultStatus::invalidParameter;
		}
		if (!DobInputGainFits<Type>(inputGainNow)) {
			return ResultStatus::outOfRange;
		}
		gain = static_cast<Type>(outputGain);
		inputGain = inputGainNow;
		inverseInputGain = Type(1) / inputGainNow;
		return ResultStatus::ok;
	}


	// Sets the time constant of the Q filter in seconds. A value that is not a number is refused with outOfRange, a value of zero or less
	// with invalidParameter, and a value below the sampling period with outOfRange. A refused value keeps the old one.
	template<std::floating_point F>
	ResultStatus SetQTimeConstant(F tauSeconds) {
		if (!Setters::ValueFits<Type>(tauSeconds)) {
			return ResultStatus::outOfRange;
		}
		const Type value = static_cast<Type>(tauSeconds);
		if (!(value > Type(0))) {
			return ResultStatus::invalidParameter;
		}
		if (value * rate < Type(1)) {
			return ResultStatus::outOfRange;
		}
		timeConstant = value;
		SetCoefficients();
		return ResultStatus::ok;
	}


private:
	// The held estimate: the output of the last stage, which a skipped tick leaves as it was, so it is the last estimate returned.
	Type Held() const {
		if constexpr (secondOrder) {
			return second.value;
		} else {
			return first;
		}
	}


	// The coefficients of the first-order stage, from the time constant: c = Ts / tq, keep = 1 / (1 + c) and add = c / (1 + c). The add is
	// computed directly, not as 1 - keep: keep rounds near 1, and for a small c that rounding would be most of add.
	void SetCoefficients() {
		const Type c = period / timeConstant;
		keep = Type(1) / (Type(1) + c);
		add = c / (Type(1) + c);
	}
};


}
