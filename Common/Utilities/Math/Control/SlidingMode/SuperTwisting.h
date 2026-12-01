#pragma once
#include <Utilities/Math/Control/SlidingMode/SuperTwistingBuilder.h>
#include <Utilities/Math/MathUtilities.h>
#include <Utilities/Math/Motion/RateKernel.h>
#include <Utilities/Math/Setters.h>
#include <Utilities/Math/Signal/Range.h>
#include <Utilities/Math/SquareRoot.h>
#include <Utilities/Result/ResultStatus.h>
#include <concepts>
#include <cstdint>
#include <type_traits>


// Discrete super-twisting sliding-mode controller. With the sliding variable s (SetSliding) and the integrator state z, one tick
// (Resolve) forms the command
//   u = -k1 sqrt(|s|) sign(s) + z,
// holds it in the output limits and moves it at most rate * h from the previous output, and then steps the integrator
//   z <- z - k2 sign(s) h,
// with h the period (1 / FixedRate). The integrator is not moved by the output limits, so a clamped command still integrates the
// switching term.
//
// The gain condition for a perturbation bound L on the second channel is Moreno and Osorio, CDC 2008, Theorem 3, eq. (7), with the
// perturbation of the first channel zero (delta1 = 0, delta2 = L):
//   k1 > 0,   k2 > 3 L + 2 L^2 / k1^2.
// With Perturbation(L) alone, the gains are computed: k1 = 2 sqrt(L) and k2 = twice the boundary (7 L), so the condition holds with a
// margin. With Gains(k1, k2) and Perturbation(L) together, the gains are checked and refused when they fail the condition. The sign
// gain keeps the name k2 of the API; the source calls it k3. The sign of zero is zero.
namespace Control {


struct SuperTwistingNoState {
};


template<typename Type>
struct SuperTwistingRate {
	Type limit{};
	Type previous{};
};


namespace SuperTwistingDetail {


// The sign gain's boundary under the condition: 3 L + 2 L^2 / k1^2 (eq. 7 with delta1 = 0, delta2 = L). A sign gain above it passes.
template<std::floating_point Type>
constexpr Type SignGainBoundary(Type k1, Type bound) {
	return Type(3) * bound + Type(2) * bound * bound / (k1 * k1);
}


// The square root of a positive constant, at compile time: Newton's iteration, which converges from any positive start.
template<std::floating_point Type>
constexpr Type ConstantRoot(Type value) {
	Type guess = value > Type(1) ? value : Type(1);
	for (int step = 0; step < 64; step++) {
		guess = (guess + value / guess) / Type(2);
	}
	return guess;
}


}


template<auto (*Make)()>
class SuperTwisting {
public:
	using Config = decltype(Make());
	using Type = typename Config::ValueType;


	template<typename Tag>
	static constexpr bool Has = Config::template Has<Tag>;


private:
	static constexpr SuperTwistingSettings<Type> config = Make().settings;
	static constexpr bool hasGains = Has<SuperTwistingTag::Gains>;
	static constexpr bool hasPerturbation = Has<SuperTwistingTag::Perturbation>;
	static constexpr bool hasLimits = Has<SuperTwistingTag::OutputLimits>;
	static constexpr bool hasRate = Has<SuperTwistingTag::OutputRateLimit>;

	static_assert(hasGains || hasPerturbation, "SuperTwisting: choose the gains with Gains(k1, k2) or the bound with Perturbation(L)");
	static_assert(Has<SuperTwistingTag::FixedRate>, "SuperTwisting: choose the tick rate with FixedRate(hz)");
	static_assert(!(hasGains && hasPerturbation) || config.k2 > SuperTwistingDetail::SignGainBoundary<Type>(config.k1, config.bound),
		"SuperTwisting: the gains fail the Moreno and Osorio condition for Perturbation(L)");

	// The gains of a Perturbation(L) alone: k1 = 2 sqrt(L), and k2 twice the boundary at that k1.
	static constexpr Type perturbationK1 = hasPerturbation ? Type(2) * SuperTwistingDetail::ConstantRoot<Type>(config.bound) : Type(0);
	static constexpr Type perturbationK2 = hasPerturbation
		? Type(2) * SuperTwistingDetail::SignGainBoundary<Type>(perturbationK1, config.bound)
		: Type(0);
	static constexpr Type initialK1 = hasGains ? config.k1 : perturbationK1;
	static constexpr Type initialK2 = hasGains ? config.k2 : perturbationK2;
	static constexpr Type period = Type(1) / static_cast<Type>(config.frequency);

	using LimitField = std::conditional_t<hasLimits, Signal::Range<Type>, SuperTwistingNoState>;
	using RateField = std::conditional_t<hasRate, SuperTwistingRate<Type>, SuperTwistingNoState>;

	static constexpr LimitField InitialLimits() {
		if constexpr (hasLimits) {
			return config.limits;
		} else {
			return LimitField{};
		}
	}


	static constexpr RateField InitialRate() {
		if constexpr (hasRate) {
			return RateField{config.rate, Type(0)};
		} else {
			return RateField{};
		}
	}


	// True for a value that is neither a NaN nor an infinity: x - x is zero only for a finite x.
	template<typename F>
	static constexpr bool IsFinite(F value) {
		return value - value == F(0);
	}


	static constexpr Type Clamp(Type value, Type low, Type high) {
		if (value < low) {
			return low;
		}
		if (value > high) {
			return high;
		}
		return value;
	}


	Type k1 = initialK1;
	Type k2 = initialK2;
	[[no_unique_address]] LimitField limits = InitialLimits();
	[[no_unique_address]] RateField rateState = InitialRate();
	Type sliding{};
	Type integrator{};


	// The output: the command held in the limits, then moved at most one rate step from the previous output.
	Type Apply(Type command) {
		Type applied = command;

		if constexpr (hasLimits) {
			applied = Clamp(applied, limits.minimum, limits.maximum);
		}
		if constexpr (hasRate) {
			const Type step = rateState.limit * period;
			applied = Motion::MoveToward<Type>(rateState.previous, applied, step, step);
			rateState.previous = applied;
		}
		return applied;
	}


	// True when a sign gain k2 with the square root gain k1 satisfies the condition for the bound (always true without a bound).
	static constexpr bool ConditionHolds(Type gainK1, Type gainK2) {
		if constexpr (hasPerturbation) {
			return gainK2 > SuperTwistingDetail::SignGainBoundary<Type>(gainK1, config.bound);
		} else {
			return true;
		}
	}


public:
	// The sliding variable of the next tick: the error the controller acts on.
	constexpr void SetSliding(Type value) {
		sliding = value;
	}


	// Replaces the two gains. A NaN, an infinity or a value that is not positive is refused with invalidParameter, and so is a sign gain
	// that fails the condition of the perturbation bound; a value that does not fit the number type is refused with outOfRange. The old
	// gains stay in each case.
	template<typename F>
	requires Setters::SetterValue<F, Type>
	constexpr ResultStatus SetGains(F newK1, F newK2) {
		if (!IsFinite(newK1) || !IsFinite(newK2) || !(newK1 > F(0)) || !(newK2 > F(0))) {
			return ResultStatus::invalidParameter;
		}
		if (!Setters::ValueFits<Type>(newK1) || !Setters::ValueFits<Type>(newK2)) {
			return ResultStatus::outOfRange;
		}

		const Type candidateK1 = Setters::ToNumber<Type>(newK1);
		const Type candidateK2 = Setters::ToNumber<Type>(newK2);
		if (!ConditionHolds(candidateK1, candidateK2)) {
			return ResultStatus::invalidParameter;
		}

		k1 = candidateK1;
		k2 = candidateK2;
		return ResultStatus::ok;
	}


	// Replaces the output limits. A NaN or an infinity, or a minimum above the maximum, is refused with invalidParameter; a bound that
	// does not fit the number type with outOfRange. The old limits stay.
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


	// Clears the integrator and the previous output. A NaN in either is not recovered by the law, so a caller that sees one calls this.
	constexpr void Reset() {
		integrator = Type(0);
		if constexpr (hasRate) {
			rateState.previous = Type(0);
		}
	}


	// One tick: the command from the sliding variable and the integrator, the output held and rate-limited, then the integrator's step.
	Type Resolve() {
		const Type magnitude = sliding < Type(0) ? -sliding : sliding;
		const Type sign = MathUtilities::Sign<Type>(sliding);

		const Type command = Type(0) - k1 * SquareRoot<Type>(magnitude) * sign + integrator;
		const Type applied = Apply(command);

		integrator = integrator - k2 * sign * period;
		return applied;
	}
};


}
