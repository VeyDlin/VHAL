#pragma once
#include <Utilities/CompileTime/Require.h>
#include <Utilities/Math/Control/ControlCommon.h>
#include <Utilities/Math/Setters.h>
#include <Utilities/Math/Signal/Range.h>
#include <concepts>
#include <cstdint>
#include <type_traits>


// The configuration of the ADRC block (Adrc.h). The builder records the choices as tags in its type, so each module is a type that the
// block reads at compile time. A module that is not chosen is not in the type, and the block has no member for it.
//
// Reference for the bandwidth parameterisation: Gao (2003), "Scaling and bandwidth-parameterization based controller tuning", ACC 2003.
namespace Control {


namespace AdrcTag {

struct FirstOrder {
};


struct SecondOrder {
};


struct InputGain {
};


struct Bandwidths {
};


struct FixedRate {
};


struct OutputLimits {
};


struct OutputRateLimit {
};


struct DisturbanceClamp {
};

}


// The values of a configuration. The bandwidths are the control bandwidth wc and the observer bandwidth wo, in 1/s. The limits hold
// the applied input in [minimum, maximum]; the rate is the most the applied input moves per second; the clamp bounds the disturbance
// estimate to [-limit, limit]. Each is used only when its module is chosen.
template<std::floating_point Type>
struct AdrcSettings {
	Type inputGain{};
	Type controlBandwidth{};
	Type observerBandwidth{};
	Signal::Range<Type> outputLimits{};
	Type rateLimit{};
	Type disturbanceLimit{};
	std::uint32_t frequency{};
};


template<std::floating_point Type, typename... Tags>
struct AdrcBuilder {
	using ValueType = Type;


	template<typename Tag>
	static constexpr bool Has = (std::is_same_v<Tag, Tags> || ...);


	AdrcSettings<Type> settings{};


	constexpr AdrcBuilder<Type, Tags..., AdrcTag::FirstOrder> FirstOrder() const {
		Require<"ADRC: FirstOrder is given twice">(!Has<AdrcTag::FirstOrder>);
		return AdrcBuilder<Type, Tags..., AdrcTag::FirstOrder>{settings};
	}


	constexpr AdrcBuilder<Type, Tags..., AdrcTag::SecondOrder> SecondOrder() const {
		Require<"ADRC: SecondOrder is given twice">(!Has<AdrcTag::SecondOrder>);
		return AdrcBuilder<Type, Tags..., AdrcTag::SecondOrder>{settings};
	}


	// The input gain b0 of the plant y' = f + b0 u (first order) or y'' = f + b0 u (second order). Must not be zero (checked by the block).
	constexpr AdrcBuilder<Type, Tags..., AdrcTag::InputGain> InputGain(Type value) const {
		Require<"ADRC: InputGain is given twice">(!Has<AdrcTag::InputGain>);
		AdrcSettings<Type> next = settings;
		next.inputGain = value;
		return AdrcBuilder<Type, Tags..., AdrcTag::InputGain>{next};
	}


	// The control bandwidth wc and the observer bandwidth wo, both positive, in 1/s.
	constexpr AdrcBuilder<Type, Tags..., AdrcTag::Bandwidths> Bandwidths(Type control, Type observer) const {
		Require<"ADRC: Bandwidths is given twice">(!Has<AdrcTag::Bandwidths>);
		Require<"ADRC: Bandwidths must be finite">(IsFinite(control) && IsFinite(observer));
		AdrcSettings<Type> next = settings;
		next.controlBandwidth = control;
		next.observerBandwidth = observer;
		return AdrcBuilder<Type, Tags..., AdrcTag::Bandwidths>{next};
	}


	// The tick rate of the block, in hertz. Required.
	constexpr AdrcBuilder<Type, Tags..., AdrcTag::FixedRate> FixedRate(std::uint32_t hertz) const {
		Require<"ADRC: FixedRate is given twice">(!Has<AdrcTag::FixedRate>);
		Require<"ADRC: FixedRate needs a rate above zero">(hertz > 0);
		AdrcSettings<Type> next = settings;
		next.frequency = hertz;
		return AdrcBuilder<Type, Tags..., AdrcTag::FixedRate>{next};
	}


	// The applied input is held in [minimum, maximum]. The minimum must not be above the maximum, and both must fit the number type.
	template<std::floating_point F>
	constexpr AdrcBuilder<Type, Tags..., AdrcTag::OutputLimits> OutputLimits(F minimum, F maximum) const {
		Require<"ADRC: OutputLimits is given twice">(!Has<AdrcTag::OutputLimits>);
		Require<"ADRC: OutputLimits minimum is above its maximum">(minimum <= maximum);
		Require<"ADRC: OutputLimits bound is beyond the range of the number type">(Setters::ValueFits<Type>(minimum) &&
			Setters::ValueFits<Type>(maximum));
		AdrcSettings<Type> next = settings;
		next.outputLimits.minimum = Setters::ToNumber<Type>(minimum);
		next.outputLimits.maximum = Setters::ToNumber<Type>(maximum);
		return AdrcBuilder<Type, Tags..., AdrcTag::OutputLimits>{next};
	}


	// The applied input moves at most rate units per second. A positive rate that fits the number type.
	template<std::floating_point F>
	constexpr AdrcBuilder<Type, Tags..., AdrcTag::OutputRateLimit> OutputRateLimit(F rate) const {
		Require<"ADRC: OutputRateLimit is given twice">(!Has<AdrcTag::OutputRateLimit>);
		Require<"ADRC: OutputRateLimit needs a positive rate">(rate > F(0));
		Require<"ADRC: OutputRateLimit rate is beyond the range of the number type">(Setters::ValueFits<Type>(rate));
		AdrcSettings<Type> next = settings;
		next.rateLimit = Setters::ToNumber<Type>(rate);
		return AdrcBuilder<Type, Tags..., AdrcTag::OutputRateLimit>{next};
	}


	// The disturbance estimate (z3 or z2) is held in [-limit, limit]. A positive limit that fits the number type.
	template<std::floating_point F>
	constexpr AdrcBuilder<Type, Tags..., AdrcTag::DisturbanceClamp> DisturbanceClamp(F limit) const {
		Require<"ADRC: DisturbanceClamp is given twice">(!Has<AdrcTag::DisturbanceClamp>);
		Require<"ADRC: DisturbanceClamp needs a positive limit">(limit > F(0));
		Require<"ADRC: DisturbanceClamp limit is beyond the range of the number type">(Setters::ValueFits<Type>(limit));
		AdrcSettings<Type> next = settings;
		next.disturbanceLimit = Setters::ToNumber<Type>(limit);
		return AdrcBuilder<Type, Tags..., AdrcTag::DisturbanceClamp>{next};
	}
};


}
