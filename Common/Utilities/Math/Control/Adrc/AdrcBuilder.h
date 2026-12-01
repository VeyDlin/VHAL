#pragma once
#include <concepts>
#include <cstdint>
#include <type_traits>


// The configuration of the ADRC block (Adrc.h). The builder records the choices as tags in its type, so each module is a type that the
// block reads at compile time. A module that is not chosen is not in the type, and the block has no member for it.
//
// Reference for the bandwidth parameterisation: Gao (2003), "Scaling and bandwidth-parameterization based controller tuning", ACC 2003.
namespace Control {


template<typename Type>
concept AdrcScalar = std::floating_point<Type>;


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

}


// The values of a configuration. The bandwidths are the control bandwidth wc and the observer bandwidth wo, in 1/s.
template<AdrcScalar Type>
struct AdrcSettings {
	Type inputGain{};
	Type controlBandwidth{};
	Type observerBandwidth{};
	std::uint32_t frequency{};
};


template<AdrcScalar Type, typename... Tags>
struct AdrcBuilder {
	using ValueType = Type;


	template<typename Tag>
	static constexpr bool Has = (std::is_same_v<Tag, Tags> || ...);


	AdrcSettings<Type> settings{};


	constexpr AdrcBuilder<Type, Tags..., AdrcTag::FirstOrder> FirstOrder() const {
		return AdrcBuilder<Type, Tags..., AdrcTag::FirstOrder>{settings};
	}


	constexpr AdrcBuilder<Type, Tags..., AdrcTag::SecondOrder> SecondOrder() const {
		return AdrcBuilder<Type, Tags..., AdrcTag::SecondOrder>{settings};
	}


	// The input gain b0 of the plant y' = f + b0 u (first order) or y'' = f + b0 u (second order). Must not be zero (checked by the block).
	constexpr AdrcBuilder<Type, Tags..., AdrcTag::InputGain> InputGain(Type value) const {
		AdrcSettings<Type> next = settings;
		next.inputGain = value;
		return AdrcBuilder<Type, Tags..., AdrcTag::InputGain>{next};
	}


	// The control bandwidth wc and the observer bandwidth wo, both positive, in 1/s.
	constexpr AdrcBuilder<Type, Tags..., AdrcTag::Bandwidths> Bandwidths(Type control, Type observer) const {
		AdrcSettings<Type> next = settings;
		next.controlBandwidth = control;
		next.observerBandwidth = observer;
		return AdrcBuilder<Type, Tags..., AdrcTag::Bandwidths>{next};
	}


	// The tick rate of the block, in hertz. Required.
	constexpr AdrcBuilder<Type, Tags..., AdrcTag::FixedRate> FixedRate(std::uint32_t hertz) const {
		AdrcSettings<Type> next = settings;
		next.frequency = hertz;
		return AdrcBuilder<Type, Tags..., AdrcTag::FixedRate>{next};
	}
};


}
