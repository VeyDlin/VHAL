#pragma once
#include <Utilities/Math/Control/Adrc/AdrcBuilder.h>
#include <Utilities/Math/Control/ControlCommon.h>
#include <Utilities/Math/Setters.h>
#include <Utilities/Math/Signal/Range.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <cstddef>
#include <limits>
#include <type_traits>


// Active disturbance rejection control: a linear extended state observer (ESO) and a proportional law (first order) or a
// proportional-derivative law (second order). The optional modules are output limits, an output rate limit and a disturbance clamp.
//
// Plant: y' = f + b0 u (first order) or y'' = f + b0 u (second order), with f the total disturbance and b0 the input gain.
//
// Observer, bandwidth form, as restated in arXiv 2305.16705, eqs. 12 to 14, 34 and 35 (citing Gao 2003), with the observer bandwidth wo.
// The error is e = z1 - y, and the characteristic polynomial of the error is (s + wo)^2 (first order) or (s + wo)^3 (second order).
// Matching the coefficients gives the gains:
//   first order:  beta1 = 2 wo, beta2 = wo^2;  z1' = z2 + b0 u - beta1 e,  z2' = -beta2 e.
//   second order: beta1 = 3 wo, beta2 = 3 wo^2, beta3 = wo^3;
//                 z1' = z2 - beta1 e,  z2' = z3 + b0 u - beta2 e,  z3' = -beta3 e.
// z1 estimates y, z2 estimates y' (second order) or f (first order), and z3 estimates f (second order).
//
// Control law, with the closed loop of the nominal plant (y' or y'' equal to the law) at the characteristic polynomial (s + wc)^n:
//   first order:  u = (kp (v - z1) - z2) / b0,                kp = wc.
//   second order: u = (kp (v - z1) - kd z2 - z3) / b0,        kp = wc^2, kd = 2 wc.
// The block stores 1 / b0 (set at compile time, and by SetInputGain) and multiplies by it, so a tick does no division.
// The derivative of the reference is taken as zero in this core.
//
// One tick (Resolve) of length h = 1 / f: the command is formed from the estimates the tick starts with; the output limits and the rate
// limit give the applied input; the observer steps with the applied input and the measurement; the disturbance clamp bounds the
// disturbance estimate. Resolve returns the applied input. Without the optional modules, the applied input is the command.
//
// The observer steps by forward Euler, whose error has the eigenvalue 1 - h wo. The block therefore requires wo h below 2, both at
// compile time and in SetObserverBandwidth.
namespace Control {


template<auto (*Make)()>
class Adrc {
public:
	using Config = decltype(Make());
	using Type = typename Config::ValueType;


	template<typename Tag>
	static constexpr bool Has = Config::template Has<Tag>;


	static constexpr bool isSecondOrder = Has<AdrcTag::SecondOrder>;


private:
	static_assert(Has<AdrcTag::FirstOrder> != Has<AdrcTag::SecondOrder>, "ADRC: choose FirstOrder or SecondOrder");
	static_assert(Has<AdrcTag::InputGain>, "ADRC: choose the input gain with InputGain(b0)");
	static_assert(Has<AdrcTag::Bandwidths>, "ADRC: choose the bandwidths with Bandwidths(wc, wo)");
	static_assert(Has<AdrcTag::FixedRate>, "ADRC: choose the tick rate with FixedRate(hz)");


	static constexpr bool hasLimits = Has<AdrcTag::OutputLimits>;
	static constexpr bool hasRate = Has<AdrcTag::OutputRateLimit>;
	static constexpr bool hasClamp = Has<AdrcTag::DisturbanceClamp>;


	static constexpr AdrcSettings<Type> settings = Make().settings;
	static_assert(settings.inputGain != Type(0), "ADRC: InputGain must not be zero");
	static_assert(IsFinite(settings.inputGain), "ADRC: InputGain must be finite");
	static_assert(settings.inputGain == Type(0) || IsFinite(Type(1) / settings.inputGain), "ADRC: the reciprocal of InputGain must be finite");
	static_assert(settings.controlBandwidth > Type(0) && settings.observerBandwidth > Type(0), "ADRC: the bandwidths must be positive");
	static_assert(!isSecondOrder || settings.controlBandwidth <= std::numeric_limits<Type>::max() / settings.controlBandwidth, "ADRC: the second order gain wc squared must fit the number type");
	static_assert(settings.frequency > 0, "ADRC: the tick rate must be positive");


	static constexpr Type h = Type(1) / Type(settings.frequency);
	static_assert(settings.observerBandwidth * h < Type(2), "ADRC: the observer bandwidth times the tick must be below 2");


	// The reciprocal of the configured input gain, computed here at compile time. The law multiplies by it, so no tick divides.
	static constexpr Type initialInverseGain = Type(1) / settings.inputGain;


	// The gains of the second order law alone: beta3 of the observer and kd of the law. A first order block holds neither.
	using SecondOrderField = std::conditional_t<isSecondOrder, Type, NoState>;
	using LimitsField = std::conditional_t<hasLimits, Signal::Range<Type>, NoState>;
	using RateField = std::conditional_t<hasRate, OutputRateState<Type>, NoState>;
	using ClampField = std::conditional_t<hasClamp, Type, NoState>;


	// The gains the setters change, from the bandwidths: the observer gains beta1, beta2, beta3 (from wo), the law gains kp and kd (from wc),
	// and the input gain b0. They start at the configured values, and each setter recomputes the gains of its bandwidth. The reciprocal of b0
	// is stored with b0, so the law multiplies by it and never divides.
	Type b0 = settings.inputGain;
	Type inverseInputGain = initialInverseGain;
	Type beta1 = ObserverGain1(settings.observerBandwidth);
	Type beta2 = ObserverGain2(settings.observerBandwidth);
	[[no_unique_address]] SecondOrderField beta3 = InitialBeta3();
	Type kp = ProportionalGain(settings.controlBandwidth);
	[[no_unique_address]] SecondOrderField kd = InitialKd();

	Type z1{};
	Type z2{};
	[[no_unique_address]] std::conditional_t<isSecondOrder, Type, NoState> z3{};
	[[no_unique_address]] LimitsField limits = InitialLimits();
	[[no_unique_address]] RateField rateState = InitialRate();
	[[no_unique_address]] ClampField clampLimit = InitialClamp();
	Type reference{};


public:
	// The reference v of the next ticks.
	constexpr void SetReference(Type value) {
		reference = value;
	}


	// Clears the observer state (z1, z2 and z3) and the previous applied input of the rate limit to zero. The reference, the gains, the
	// limits, the rate and the clamp are kept. A NaN in the observer is cleared here, and nowhere else.
	constexpr void Reset() {
		z1 = Type(0);
		z2 = Type(0);
		if constexpr (isSecondOrder) {
			z3 = Type(0);
		}
		if constexpr (hasRate) {
			rateState.previous = Type(0);
		}
	}


	// Replaces the output limits. A NaN or an infinity, or a minimum above the maximum, is refused with invalidParameter; a bound that
	// does not fit the number type is refused with outOfRange. The old limits stay.
	template<typename F>
	requires Setters::SetterValue<F, Type>
	constexpr ResultStatus SetOutputLimits(F minimum, F maximum) requires (hasLimits) {
		if (!IsFinite(minimum) || !IsFinite(maximum)) {
			return ResultStatus::invalidParameter;
		}
		if (!Setters::ValueFits<Type>(minimum) || !Setters::ValueFits<Type>(maximum)) {
			return ResultStatus::outOfRange;
		}
		const Type low = Setters::ToNumber<Type>(minimum);
		const Type high = Setters::ToNumber<Type>(maximum);
		if (!(low <= high)) {
			return ResultStatus::invalidParameter;
		}

		limits.minimum = low;
		limits.maximum = high;
		return ResultStatus::ok;
	}


	// Replaces the output rate limit (per second). A NaN, an infinity or a value that is not positive is refused with invalidParameter;
	// a value that does not fit the number type with outOfRange. The old rate stays.
	template<typename F>
	requires Setters::SetterValue<F, Type>
	constexpr ResultStatus SetRateLimit(F value) requires (hasRate) {
		if (!IsFinite(value) || !(value > F(0))) {
			return ResultStatus::invalidParameter;
		}
		if (!Setters::ValueFits<Type>(value)) {
			return ResultStatus::outOfRange;
		}

		rateState.limit = Setters::ToNumber<Type>(value);
		return ResultStatus::ok;
	}


	// Replaces the disturbance clamp. The same refusals as SetRateLimit.
	template<typename F>
	requires Setters::SetterValue<F, Type>
	constexpr ResultStatus SetDisturbanceLimit(F value) requires (hasClamp) {
		if (!IsFinite(value) || !(value > F(0))) {
			return ResultStatus::invalidParameter;
		}
		if (!Setters::ValueFits<Type>(value)) {
			return ResultStatus::outOfRange;
		}

		clampLimit = Setters::ToNumber<Type>(value);
		return ResultStatus::ok;
	}


	// Replaces the control bandwidth wc (1/s). A NaN, an infinity or a value that is not positive is refused with invalidParameter; a value
	// that does not fit the number type with outOfRange, and so is a second order wc whose square does not fit (the gain kp = wc^2). The
	// old bandwidth stays.
	template<typename F>
	requires Setters::SetterValue<F, Type>
	constexpr ResultStatus SetControlBandwidth(F value) {
		if (!IsFinite(value) || !(value > F(0))) {
			return ResultStatus::invalidParameter;
		}
		if (!Setters::ValueFits<Type>(value)) {
			return ResultStatus::outOfRange;
		}

		const Type next = Setters::ToNumber<Type>(value);
		if (!IsFinite(ProportionalGain(next))) {
			return ResultStatus::outOfRange;
		}
		kp = ProportionalGain(next);
		if constexpr (isSecondOrder) {
			kd = Type(2) * next;
		}
		return ResultStatus::ok;
	}


	// Replaces the input gain b0. A NaN or an infinity, or a zero, is refused with invalidParameter; a value that does not fit the number
	// type, or whose reciprocal 1 / b0 does not, with outOfRange. The old gain stays.
	template<typename F>
	requires Setters::SetterValue<F, Type>
	constexpr ResultStatus SetInputGain(F value) {
		if (!IsFinite(value) || value == F(0)) {
			return ResultStatus::invalidParameter;
		}
		if (!Setters::ValueFits<Type>(value)) {
			return ResultStatus::outOfRange;
		}

		const Type next = Setters::ToNumber<Type>(value);
		if (!IsFinite(Type(1) / next)) {
			return ResultStatus::outOfRange;
		}
		b0 = next;
		inverseInputGain = Type(1) / b0;
		return ResultStatus::ok;
	}


	// Replaces the observer bandwidth wo (1/s). A NaN, an infinity or a value that is not positive is refused with invalidParameter, and so
	// is a value with wo h at 2 or more: the forward Euler step of the observer is stable only below 2. A value that does not fit the
	// number type is refused with outOfRange. The old bandwidth stays.
	template<typename F>
	requires Setters::SetterValue<F, Type>
	constexpr ResultStatus SetObserverBandwidth(F value) {
		if (!IsFinite(value) || !(value > F(0))) {
			return ResultStatus::invalidParameter;
		}
		if (!Setters::ValueFits<Type>(value)) {
			return ResultStatus::outOfRange;
		}

		const Type next = Setters::ToNumber<Type>(value);
		if (!(next * h < Type(2))) {
			return ResultStatus::invalidParameter;
		}

		beta1 = ObserverGain1(next);
		beta2 = ObserverGain2(next);
		if constexpr (isSecondOrder) {
			beta3 = ObserverGain3(next);
		}
		return ResultStatus::ok;
	}


	// One tick: the applied input from the estimates, then the observer's update with that input and the measurement y. Returns u.
	constexpr Type Resolve(Type measurement) {
		const Type error = z1 - measurement;
		const Type applied = Apply(Command());

		if constexpr (isSecondOrder) {
			const Type z1Next = z1 + h * (z2 - beta1 * error);
			const Type z2Next = z2 + h * (z3 + b0 * applied - beta2 * error);

			z3 = z3 + h * (-beta3 * error);
			z1 = z1Next;
			z2 = z2Next;
		} else {
			const Type z1Next = z1 + h * (z2 + b0 * applied - beta1 * error);

			z2 = z2 + h * (-beta2 * error);
			z1 = z1Next;
		}

		if constexpr (hasClamp) {
			if constexpr (isSecondOrder) {
				z3 = std::clamp(z3, -clampLimit, clampLimit);
			} else {
				z2 = std::clamp(z2, -clampLimit, clampLimit);
			}
		}

		return applied;
	}


	// The disturbance estimate: z3 (second order) or z2 (first order).
	constexpr Type Disturbance() const {
		if constexpr (isSecondOrder) {
			return z3;
		} else {
			return z2;
		}
	}


private:
	static constexpr Type ObserverGain1(Type observer) {
		return isSecondOrder ? Type(3) * observer : Type(2) * observer;
	}


	static constexpr Type ObserverGain2(Type observer) {
		return isSecondOrder ? Type(3) * observer * observer : observer * observer;
	}


	static constexpr Type ObserverGain3(Type observer) {
		return observer * observer * observer;
	}


	static constexpr Type ProportionalGain(Type control) {
		return isSecondOrder ? control * control : control;
	}


	static constexpr SecondOrderField InitialBeta3() {
		if constexpr (isSecondOrder) {
			return ObserverGain3(settings.observerBandwidth);
		} else {
			return NoState{};
		}
	}


	static constexpr SecondOrderField InitialKd() {
		if constexpr (isSecondOrder) {
			return Type(2) * settings.controlBandwidth;
		} else {
			return NoState{};
		}
	}


	static constexpr LimitsField InitialLimits() {
		if constexpr (hasLimits) {
			return settings.outputLimits;
		} else {
			return NoState{};
		}
	}


	static constexpr RateField InitialRate() {
		if constexpr (hasRate) {
			return OutputRateState<Type>{settings.rateLimit, Type(0)};
		} else {
			return NoState{};
		}
	}


	static constexpr ClampField InitialClamp() {
		if constexpr (hasClamp) {
			return settings.disturbanceLimit;
		} else {
			return NoState{};
		}
	}


	// The command from the estimates the tick starts with.
	constexpr Type Command() const {
		if constexpr (isSecondOrder) {
			return (kp * (reference - z1) - kd * z2 - z3) * inverseInputGain;
		} else {
			return (kp * (reference - z1) - z2) * inverseInputGain;
		}
	}


	// The applied input: the command held in the output limits, then moved at most one rate step from the previous applied input.
	constexpr Type Apply(Type command) {
		Type applied = command;

		if constexpr (hasLimits) {
			applied = HoldInLimits<Type>(applied, limits);
		}
		if constexpr (hasRate) {
			applied = MoveAtRate<Type>(applied, rateState, h);
		}
		return applied;
	}
};


}
