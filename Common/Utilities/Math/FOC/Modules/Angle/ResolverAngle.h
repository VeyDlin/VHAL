#pragma once
#include <Utilities/Math/FOC/LoopBuilder.h>
#include <Utilities/Math/FOC/LoopState.h>
#include <Utilities/Math/FOC/Modules/Angle/AbsoluteSensor.h>
#include <Utilities/Math/FOC/Resolver.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Result/ResultStatus.h>


// Electrical angle from a resolver (Resolver.h). The resolver turns the encoder count into the mechanical angle of the shaft in Q24
// turns; this module reads that angle, takes it in the number type, and applies the pole pairs as AbsoluteSensor does:
// theta = wrap((mechanical - zero) * pole pairs). The resolver scale is 2^30 / steps per turn in Q30 (rounded down), so a count
// of a power-of-two steps value gives its angle exactly. For IQ the pole pairs must be below 2^(31 - Q), as for AbsoluteSensor.
//
// The zero offset starts at zero and changes at run time (SetZeroOffset). The builder takes no zero value.
namespace FOC {


namespace Tag {


struct ResolverAngle;


}


// The builder method of the resolver.
template<typename Self>
struct ResolverAngleApi;


// The run-time setters of the resolver: the raw count, and the zero offset.
template<typename Self, typename T>
struct ResolverAngleRuntime;


namespace Tag {


struct ResolverAngle : ModuleTag<Role::angleSource, ResolverAngle> {
	// The build-time values: the pole pairs, and the resolver scale in Q30 turns per count.
	template<RealType T>
	struct Config {
		uint32 polePairs = 1;
		uint32 mechScaler = 0;
	};


	// The run-time values: the resolver with its raw count, the mechanical angle in turns, and the zero offset.
	template<RealType T, typename Chain>
	struct Data : ZeroField<T, true> {
		Resolver resolver;
		T mechanical = T(0);
	};


	template<typename Self>
	using Builder = ResolverAngleApi<Self>;


	template<typename Self, typename T>
	using Runtime = ResolverAngleRuntime<Self, T>;


	// The Q24 turns of the resolver as the number type: an IQ takes the raw value shifted to its own Q, a float or double divides
	// by 2^24, which is exact.
	template<RealType T>
	static constexpr T FromQ24(int32 turnsQ24) {
		if constexpr (IQType<T>) {
			if constexpr (T::q <= 24) {
				return T::FromRaw(turnsQ24 >> (24 - T::q));
			} else {
				return T::FromRaw(static_cast<int32>(static_cast<int64>(turnsQ24) << (T::q - 24)));
			}
		} else {
			return static_cast<T>(turnsQ24) / static_cast<T>(1 << 24);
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


	template<typename Chain, typename Bus>
	static constexpr void Init(const Chain& chain, Bus& bus) {
		using T = typename Chain::ValueType;
		const Config<T>& config = chain;
		Data<T, Chain>& data = LoopAccess::template DataOf<ResolverAngle>(bus);
		data.resolver.parameters.mechScaler = config.mechScaler;
	}


	// The resolver reads its count, and the mechanical angle is taken from it; the electrical angle is then the same product as
	// AbsoluteSensor.
	template<typename Chain, typename Bus>
	static constexpr void Step(const Chain& chain, LoopState<typename Chain::ValueType>& state, Bus& bus) {
		using T = typename Chain::ValueType;
		const Config<T>& config = chain;
		Data<T, Chain>& data = LoopAccess::template DataOf<ResolverAngle>(bus);
		data.resolver.Resolve();
		data.mechanical = FromQ24<T>(data.resolver.Get().mechTheta);
		T mechanicalTurn = AbsoluteSensor::Fraction<T>(data.mechanical - ZeroOf<T>(data));
		state.theta = AbsoluteSensor::Fraction<T>(mechanicalTurn * config.polePairs);
	}


	template<RealType T>
	static constexpr T ZeroOf(const ZeroField<T, true>& field) {
		return field.zeroOffset;
	}


	// The count and the mechanical angle go back to zero; the zero offset is kept.
	template<typename Bus>
	static constexpr void Reset(Bus& bus) {
		using T = typename Bus::ValueType;
		Data<T, typename Bus::Config>& data = LoopAccess::template DataOf<ResolverAngle>(bus);
		data.resolver.Set(0);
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
		if constexpr (Self::template Has<Tag::ResolverAngle>) {
			Require<"FOC: ResolverAngle is given twice">(false);
			return self;
		} else {
			typename Tag::ResolverAngle::template Config<typename Self::ValueType> value;
			value.polePairs = polePairs;
			value.mechScaler = static_cast<uint32>((uint64(1) << 30) / stepsPerTurn);
			return self.template Add<Tag::ResolverAngle>(value);
		}
	}
};


// The run-time setters of the resolver. A raw count of any 32-bit value is a valid count. A zero offset that is NaN or infinite is
// refused with invalidParameter, and the previous zero is kept.
template<typename Self, typename T>
struct ResolverAngleRuntime {
	// The raw count of the resolver. The next Resolve reads it.
	Self& SetRaw(int32 counts) {
		Self& self = static_cast<Self&>(*this);
		LoopAccess::template DataOf<Tag::ResolverAngle>(self).resolver.Set(counts);
		return self;
	}


	ResultStatus SetZeroOffset(T turns) {
		if (turns - turns != T(0)) {
			return ResultStatus::invalidParameter;
		}
		Self& self = static_cast<Self&>(*this);
		Tag::AbsoluteSensor::SetZero(LoopAccess::template DataOf<Tag::ResolverAngle>(self), turns);
		return ResultStatus::ok;
	}
};


}
