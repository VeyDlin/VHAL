#pragma once
#include <Utilities/Math/FOC/LoopBuilder.h>
#include <Utilities/Math/FOC/LoopState.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/NumberRange.h>
#include <cmath>
#include <concepts>


// Electrical angle from an absolute sensor of the mechanical angle, in turns. theta = wrap((mechanical - zero) * pole pairs).
// The wrap is x - floor(x) for float and the low bits of the raw value for IQ (2^32 is the period of the raw value's fraction).
// For IQ the product is exact up to the range of the number type, so the pole pairs must be below 2^(31 - Q).
namespace FOC {


namespace Tag {


struct AbsoluteSensor : ModuleTag<Role::angle> {
	template<RealType T>
	static constexpr void Step(const Settings<T>& settings, LoopState<T>& state) {
		T scaled = (state.mechanical - settings.zeroOffset) * settings.polePairs;
		if constexpr (IQType<T>) {
			state.theta = T::FromRaw(scaled.raw & (T::one - 1));
		} else {
			state.theta = scaled - std::floor(scaled);
		}
	}


	template<typename Config>
	static constexpr void Validate(const Config& config) {
		using T = typename Config::ValueType;
		if constexpr (IQType<T>) {
			Require<"FOC: AbsoluteSensor pole pairs must be below 2^(31 - Q)">(config.settings.polePairs < (uint32(1) << (31 - T::q)));
		}
	}
};


// The zero offset of the sensor. It is set with the sensor and needs it.
struct ZeroOffset : ModuleTag<Role::option> {
	template<typename Config>
	static constexpr void Validate(const Config& config) {
		Require<"FOC: Zero needs AbsoluteSensor">(config.template Has<AbsoluteSensor>);
	}
};


}


template<typename Self>
struct AbsoluteSensorApi {
	// The pole pairs of the motor: electrical turns per mechanical turn.
	constexpr auto AbsoluteSensor(uint32 polePairs) const {
		const Self& self = static_cast<const Self&>(*this);
		Require<"FOC: AbsoluteSensor is given twice">(!Self::template Has<Tag::AbsoluteSensor>);
		Require<"FOC: AbsoluteSensor needs at least one pole pair">(polePairs >= 1);

		Settings<typename Self::ValueType> next = self.settings;
		next.polePairs = polePairs;
		return self.template Add<Tag::AbsoluteSensor>(next);
	}


	// The mechanical angle at electrical angle zero, in turns.
	template<std::floating_point F>
	constexpr auto Zero(F turns) const {
		using T = typename Self::ValueType;
		const Self& self = static_cast<const Self&>(*this);
		Require<"FOC: Zero is given twice">(!Self::template Has<Tag::ZeroOffset>);
		double magnitude = static_cast<double>(turns < F(0) ? -turns : turns);
		Require<"FOC: Zero value is beyond the range of the number type">(magnitude <= NumberRange<T>::maxAbs);

		Settings<T> next = self.settings;
		next.zeroOffset = RealFrom<T>(turns);
		return self.template Add<Tag::ZeroOffset>(next);
	}
};


}
