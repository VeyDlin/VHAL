#pragma once
#include <Utilities/CompileTime/Require.h>
#include <Utilities/Math/Control/ControlCommon.h>
#include <Utilities/Math/Signal/Range.h>
#include <concepts>
#include <cstdint>
#include <type_traits>


// The configuration of the super-twisting controller (SuperTwisting.h). The builder records the choices as tags in its type, so each
// module is a type that the controller reads at compile time. The number type is float or double; the IQ form is not provided, and the
// wiki page gives the reason.
namespace Control {


namespace SuperTwistingTag {

struct Gains {
};


struct Perturbation {
};


struct OutputLimits {
};


struct OutputRateLimit {
};


struct FixedRate {
};

}


// The values of a configuration: the gains k1 (of the square root) and k2 (of the sign, the source's k3), the perturbation bound L, the
// output limits, the output rate limit (per second), and the tick rate in hertz.
template<typename Type>
struct SuperTwistingSettings {
	Type k1{};
	Type k2{};
	Type bound{};
	Signal::Range<Type> limits{};
	Type rate{};
	std::uint32_t frequency{};
};


template<std::floating_point Type, typename... Tags>
struct SuperTwistingBuilder {
	using ValueType = Type;


	template<typename Tag>
	static constexpr bool Has = (std::is_same_v<Tag, Tags> || ...);


	SuperTwistingSettings<Type> settings{};


	// The two gains as given: k1 for the square root and k2 for the sign, both positive. Without a perturbation bound they are the law.
	constexpr SuperTwistingBuilder<Type, Tags..., SuperTwistingTag::Gains> Gains(Type k1, Type k2) const {
		Require<"SuperTwisting: Gains is given twice">(!Has<SuperTwistingTag::Gains>);
		Require<"SuperTwisting: Gains needs finite gains k1 and k2">(IsFinite(k1) && IsFinite(k2));
		Require<"SuperTwisting: Gains needs positive gains k1 and k2">(k1 > Type(0) && k2 > Type(0));
		SuperTwistingSettings<Type> next = settings;
		next.k1 = k1;
		next.k2 = k2;
		return SuperTwistingBuilder<Type, Tags..., SuperTwistingTag::Gains>{next};
	}


	// The bound L on the derivative of the perturbation in the second channel, positive. With no Gains, the gains are computed from L.
	constexpr SuperTwistingBuilder<Type, Tags..., SuperTwistingTag::Perturbation> Perturbation(Type bound) const {
		Require<"SuperTwisting: Perturbation is given twice">(!Has<SuperTwistingTag::Perturbation>);
		Require<"SuperTwisting: Perturbation needs a positive bound L">(bound > Type(0));
		SuperTwistingSettings<Type> next = settings;
		next.bound = bound;
		return SuperTwistingBuilder<Type, Tags..., SuperTwistingTag::Perturbation>{next};
	}


	// The output is held in [minimum, maximum]. The minimum must not be above the maximum.
	constexpr SuperTwistingBuilder<Type, Tags..., SuperTwistingTag::OutputLimits> OutputLimits(Type minimum, Type maximum) const {
		Require<"SuperTwisting: OutputLimits is given twice">(!Has<SuperTwistingTag::OutputLimits>);
		Require<"SuperTwisting: OutputLimits minimum is above its maximum">(minimum <= maximum);
		SuperTwistingSettings<Type> next = settings;
		next.limits.minimum = minimum;
		next.limits.maximum = maximum;
		return SuperTwistingBuilder<Type, Tags..., SuperTwistingTag::OutputLimits>{next};
	}


	// The output moves at most this many units per second from its previous value. One rate for both directions. Positive.
	constexpr SuperTwistingBuilder<Type, Tags..., SuperTwistingTag::OutputRateLimit> OutputRateLimit(Type rate) const {
		Require<"SuperTwisting: OutputRateLimit is given twice">(!Has<SuperTwistingTag::OutputRateLimit>);
		Require<"SuperTwisting: OutputRateLimit needs a positive rate">(rate > Type(0));
		SuperTwistingSettings<Type> next = settings;
		next.rate = rate;
		return SuperTwistingBuilder<Type, Tags..., SuperTwistingTag::OutputRateLimit>{next};
	}


	// The tick rate in hertz; the period h is its inverse. Positive.
	constexpr SuperTwistingBuilder<Type, Tags..., SuperTwistingTag::FixedRate> FixedRate(std::uint32_t hertz) const {
		Require<"SuperTwisting: FixedRate is given twice">(!Has<SuperTwistingTag::FixedRate>);
		Require<"SuperTwisting: FixedRate needs a positive rate">(hertz > 0);
		SuperTwistingSettings<Type> next = settings;
		next.frequency = hertz;
		return SuperTwistingBuilder<Type, Tags..., SuperTwistingTag::FixedRate>{next};
	}
};


}
