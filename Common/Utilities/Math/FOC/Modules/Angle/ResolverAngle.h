#pragma once
#include <Utilities/Math/FOC/LoopBuilder.h>
#include <Utilities/Math/FOC/LoopState.h>
#include <Utilities/Math/FOC/Modules/Angle/AbsoluteSensor.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Result/ResultStatus.h>


// Electrical angle from a resolver's encoder count. The count is a signed 32-bit number of steps; the mechanical angle is the count
// modulo the steps per turn, divided by the steps: a count of stepsPerTurn is the same angle as zero, and a count of several turns
// gives its angle within the turn. The division is exact for a float or double up to rounding (one rounding), and for an IQ it rounds
// to the nearest raw value of Q bits, so the resolution is 1 / stepsPerTurn of a turn. Then the zero offset and the pole pairs are applied
// as AbsoluteSensor does: theta = wrap((mechanical - zero) * pole pairs).
//
// The steps per turn are a constant of the loop's configuration. The zero field exists only when the loop has Zero or Alignment, as
// for AbsoluteSensor.
namespace FOC {


namespace Tag {


struct ResolverAngle;


}


// The builder method of the resolver.
template<typename Self>
struct ResolverAngleApi;


// The run-time setter of the resolver: the raw count.
template<typename Self, typename T>
struct ResolverAngleRuntime;


namespace Tag {


struct ResolverAngle : ModuleTag<Role::angleSource, ResolverAngle> {
	// The build-time values: the pole pairs, and the steps of the resolver per mechanical turn.
	template<RealType T>
	struct Config {
		uint32 polePairs = 1;
		uint32 stepsPerTurn = 1;
	};


	// The run-time values: the raw count, the mechanical angle of the tick in turns, and the zero field when the loop has a zero.
	template<RealType T, typename Chain>
	struct Data : ZeroField<T, Chain::template Has<ZeroOffset> || Chain::template Has<Alignment>>, AngleField<T, Chain::template Has<Tag::Handover>> {
		int32 counts = 0;
		T mechanical = T(0);
	};


	template<typename Self>
	using Builder = ResolverAngleApi<Self>;


	template<typename Self, typename T>
	using Runtime = ResolverAngleRuntime<Self, T>;


	// The mechanical angle in turns of a count: the count modulo the steps, as a non-negative value below the steps, over the steps.
	// An IQ takes the nearest raw value (the steps are below 2^31, so the product with 2^Q fits 64 bits).
	template<RealType T>
	static constexpr T Turns(int32 counts, uint32 stepsPerTurn) {
		int64 steps = static_cast<int64>(stepsPerTurn);
		int64 wrapped = static_cast<int64>(counts) % steps;
		if (wrapped < 0) {
			wrapped += steps;
		}
		if constexpr (IQType<T>) {
			int64 raw = (((wrapped << T::q) * 2) + steps) / (2 * steps);
			return T::FromRaw(static_cast<int32>(raw));
		} else {
			return static_cast<T>(wrapped) / static_cast<T>(steps);
		}
	}


	template<typename Chain>
	static constexpr void Validate(const Chain& chain) {
		using T = typename Chain::ValueType;
		if constexpr (IQType<T>) {
			Require<"FOC: ResolverAngle pole pairs must be below 2^(31 - Q)">(
				static_cast<const Config<T>&>(chain).polePairs < (uint32(1) << (31 - T::q)));
		}
	}


	// The count's angle, and then the electrical angle as AbsoluteSensor takes it.
	template<typename Chain, typename Bus>
	static constexpr void Step(const Chain& chain, LoopState<typename Chain::ValueType>& state, Bus& bus) {
		using T = typename Chain::ValueType;
		const Config<T>& config = chain;
		Data<T, Chain>& data = LoopAccess::template DataOf<ResolverAngle>(bus);
		data.mechanical = Turns<T>(data.counts, config.stepsPerTurn);
		T mechanicalTurn = AbsoluteSensor::Fraction<T>(data.mechanical - AbsoluteSensor::ZeroOf<T>(data));
		T theta = AbsoluteSensor::Fraction<T>(mechanicalTurn * config.polePairs);
		if constexpr (Chain::template Has<Tag::Handover>) {
			data.angle = theta;
		} else {
			state.theta = theta;
		}
	}


	// The count and the mechanical angle go back to zero; the zero offset is kept.
	template<typename Bus>
	static constexpr void Reset(Bus& bus) {
		using T = typename Bus::ValueType;
		Data<T, typename Bus::Config>& data = LoopAccess::template DataOf<ResolverAngle>(bus);
		data.counts = 0;
		data.mechanical = T(0);
	}
};


}


template<typename Self>
struct ResolverAngleApi {
	// The pole pairs of the motor, and the steps of the resolver per mechanical turn (a count of 1 / steps turn).
	constexpr auto ResolverAngle(uint32 polePairs, uint32 stepsPerTurn) const {
		const Self& self = static_cast<const Self&>(*this);
		Require<"FOC: ResolverAngle needs at least one pole pair">(polePairs >= 1);
		Require<"FOC: ResolverAngle needs at least one step per turn">(stepsPerTurn >= 1);
		Require<"FOC: ResolverAngle steps per turn must be below 2^31">(stepsPerTurn < (uint32(1) << 31));
		if constexpr (Self::template Has<Tag::ResolverAngle>) {
			Require<"FOC: ResolverAngle is given twice">(false);
			return self;
		} else {
			typename Tag::ResolverAngle::template Config<typename Self::ValueType> value;
			value.polePairs = polePairs;
			value.stepsPerTurn = stepsPerTurn;
			return self.template Add<Tag::ResolverAngle>(value);
		}
	}
};


// The run-time setter of the resolver: the raw count, of any 32-bit value. The count is read on the next tick.
template<typename Self, typename T>
struct ResolverAngleRuntime {
	Self& SetRaw(int32 counts) {
		Self& self = static_cast<Self&>(*this);
		LoopAccess::template DataOf<Tag::ResolverAngle>(self).counts = counts;
		return self;
	}
};


}
