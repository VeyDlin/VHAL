#pragma once
#include <Utilities/CompileTime/Require.h>
#include <concepts>
#include <cstddef>
#include <type_traits>


// The configuration of the Smith predictor (SmithPredictor.h). The builder records the choices as tags in its type, so each module is
// a type that the predictor reads at compile time. The nominal model is K / (tau s + 1) in control periods (tau is the time constant in
// periods), optionally in series with an integrator 1 / s, and the model is discretized with the trapezoid of one period.
namespace Control {


namespace SmithTag {

struct MaxDelay {
};


struct FirstOrder {
};


struct Integrator {
};


struct NominalDelay {
};

}


// The values of a configuration: the model gain K and time constant tau (in periods), the buffer size in periods (the most the delay
// can be, and the capacity of the delay line), and the initial nominal delay in periods.
template<typename Type>
struct SmithSettings {
	Type gain{};
	Type timeConstant{};
	std::size_t maxDelay{};
	std::size_t nominalDelay{};
};


template<std::floating_point Type, typename... Tags>
struct SmithBuilder {
	using ValueType = Type;


	template<typename Tag>
	static constexpr bool Has = (std::is_same_v<Tag, Tags> || ...);


	SmithSettings<Type> settings{};


	// The number of periods the delay line holds, and the largest nominal delay. At least one period.
	constexpr SmithBuilder<Type, Tags..., SmithTag::MaxDelay> MaxDelay(std::size_t steps) const {
		Require<"Smith: MaxDelay is given twice">(!Has<SmithTag::MaxDelay>);
		Require<"Smith: MaxDelay needs at least one step">(steps >= 1);
		SmithSettings<Type> next = settings;
		next.maxDelay = steps;
		return SmithBuilder<Type, Tags..., SmithTag::MaxDelay>{next};
	}


	// The first-order model K / (tau s + 1): the gain positive, and the time constant in periods at least half a period. Below half a
	// period the model's pole is negative and the model rings, so its output is not bounded by the gain times the command.
	constexpr SmithBuilder<Type, Tags..., SmithTag::FirstOrder> FirstOrder(Type gain, Type timeConstant) const {
		Require<"Smith: FirstOrder is given twice">(!Has<SmithTag::FirstOrder>);
		Require<"Smith: FirstOrder needs a positive gain">(gain > Type(0));
		Require<"Smith: FirstOrder needs a time constant of at least half a period">(timeConstant >= Type(1) / Type(2));
		SmithSettings<Type> next = settings;
		next.gain = gain;
		next.timeConstant = timeConstant;
		return SmithBuilder<Type, Tags..., SmithTag::FirstOrder>{next};
	}


	// An integrator 1 / s in series with the first-order model, so the model is K / (s (tau s + 1)). It needs FirstOrder, which the predictor
	// checks on the finished configuration, so the modules may come in any order.
	constexpr SmithBuilder<Type, Tags..., SmithTag::Integrator> Integrator() const {
		Require<"Smith: Integrator is given twice">(!Has<SmithTag::Integrator>);
		return SmithBuilder<Type, Tags..., SmithTag::Integrator>{settings};
	}


	// The nominal delay at the start, in periods, at least one. It must not be above MaxDelay, which the predictor checks on the finished
	// configuration, so the modules may come in any order. The run-time setter moves it later.
	constexpr SmithBuilder<Type, Tags..., SmithTag::NominalDelay> NominalDelay(std::size_t steps) const {
		Require<"Smith: NominalDelay is given twice">(!Has<SmithTag::NominalDelay>);
		Require<"Smith: NominalDelay needs 1 to MaxDelay steps">(steps >= 1);
		SmithSettings<Type> next = settings;
		next.nominalDelay = steps;
		return SmithBuilder<Type, Tags..., SmithTag::NominalDelay>{next};
	}
};


}
