#pragma once
#include <Utilities/Math/FOC/LoopBuilder.h>
#include <Utilities/Math/FOC/LoopState.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/NumberRange.h>
#include <Utilities/Result/ResultStatus.h>
#include <cmath>
#include <concepts>


// Electrical angle from an absolute sensor of the mechanical angle, in turns. theta = wrap((mechanical - zero) * pole pairs), where
// the mechanical turns are reduced to a turn before the product and the product is reduced again.
// For IQ the product is exact up to the range of the number type, so the pole pairs must be below 2^(31 - Q).
//
// The zero offset is given to the builder (Zero, the build-time value) and can be changed while the loop runs (SetZeroOffset). The
// zero is a field of this module's data, and it exists only in a loop that has Zero or Alignment: any other loop carries no zero field.
namespace FOC {


// The zero field of the sensor data: present when the loop has Zero or Alignment, absent otherwise.
template<typename T, bool Zeroed>
struct ZeroField {
	T zeroOffset = T(0); // mechanical angle at electrical angle zero, turns
};


template<typename T>
struct ZeroField<T, false> {
};


namespace Tag {


struct AbsoluteSensor;
struct ZeroOffset;
struct Alignment;
struct ResolverAngle;


}


// The builder method of the angle source.
template<typename Self>
struct AbsoluteSensorApi;


// The builder method of the zero offset. The value is the build-time zero; SetZeroOffset changes it.
template<typename Self>
struct ZeroOffsetApi;


// The run-time setter of the angle source.
template<typename Self, typename T>
struct AbsoluteSensorRuntime;


// The run-time setter of the zero offset.
template<typename Self, typename T>
struct ZeroOffsetRuntime;


namespace Tag {


struct AbsoluteSensor : ModuleTag<Role::angleSource, AbsoluteSensor> {
	// The build-time values: the pole pairs.
	template<RealType T>
	struct Config {
		uint32 polePairs = 1;
	};


	// The run-time values of the sensor: the mechanical angle, and the zero when the loop has Zero.
	template<RealType T, typename Chain>
	struct Data : ZeroField<T, Chain::template Has<ZeroOffset> || Chain::template Has<Alignment>>, AngleField<T, Chain::template Has<Tag::Handover>> {
		T mechanical = T(0);
	};


	template<typename Self>
	using Builder = AbsoluteSensorApi<Self>;


	template<typename Self, typename T>
	using Runtime = AbsoluteSensorRuntime<Self, T>;


	template<RealType T>
	static constexpr void SetZero(ZeroField<T, true>& field, T turns) {
		field.zeroOffset = turns;
	}


	template<RealType T>
	static constexpr void SetZero(ZeroField<T, false>&, T) {
	}


	// The fraction of a turn in [0, 1). An IQ keeps the low bits of its raw value; a float subtracts the floor, and a result that
	// rounds up to 1 is 0, so the float path never returns 1.
	template<RealType T>
	static constexpr T Fraction(T turns) {
		if constexpr (IQType<T>) {
			return T::FromRaw(turns.raw & (T::one - 1));
		} else {
			T fraction = turns - std::floor(turns);
			return fraction >= T(1) ? T(0) : fraction;
		}
	}


	template<RealType T>
	static constexpr T ZeroOf(const ZeroField<T, true>& field) {
		return field.zeroOffset;
	}


	template<RealType T>
	static constexpr T ZeroOf(const ZeroField<T, false>&) {
		return T(0);
	}


	template<typename Chain>
	static constexpr void Validate(const Chain& chain) {
		using T = typename Chain::ValueType;
		if constexpr (IQType<T>) {
			Require<"FOC: AbsoluteSensor pole pairs must be below 2^(31 - Q)">(
				static_cast<const Config<T>&>(chain).polePairs < (uint32(1) << (31 - T::q)));
		}
	}


	// The mechanical turns are reduced to a turn first, so a multi-turn angle keeps its fraction in IQ (the product with the pole
	// pairs would leave the range of the type); the electrical product is then reduced again.
	template<typename Chain, typename Bus>
	static constexpr void Step(const Chain& chain, LoopState<typename Chain::ValueType>& state, Bus& bus) {
		using T = typename Chain::ValueType;
		const Config<T>& config = chain;
		Data<T, Chain>& data = LoopAccess::template DataOf<AbsoluteSensor>(bus);
		T mechanicalTurn = Fraction<T>(data.mechanical - ZeroOf<T>(data));
		T theta = Fraction<T>(mechanicalTurn * config.polePairs);
		if constexpr (Chain::template Has<Tag::Handover>) {
			data.angle = theta;
		} else {
			state.theta = theta;
		}
	}


	template<typename Bus>
	static constexpr void Reset(Bus& bus) {
		using T = typename Bus::ValueType;
		LoopAccess::template DataOf<AbsoluteSensor>(bus).mechanical = T(0);
	}


	// A mechanical angle that is NaN or infinite gives the zero vector (float and double; IQ has no such value).
	template<typename Bus>
	static constexpr bool Finite(Bus& bus) {
		using T = typename Bus::ValueType;
		if constexpr (IQType<T>) {
			return true;
		} else {
			return std::isfinite(LoopAccess::template DataOf<AbsoluteSensor>(bus).mechanical);
		}
	}
};


// The zero offset of the sensor. It is set with the sensor and needs it. Its build-time value is the initial zero of the sensor.
struct ZeroOffset : ModuleTag<Role::option, ZeroOffset> {
	template<RealType T>
	struct Config {
		T value = T(0);
	};


	template<typename Self>
	using Builder = ZeroOffsetApi<Self>;


	template<typename Self, typename T>
	using Runtime = ZeroOffsetRuntime<Self, T>;


	template<typename Chain>
	static constexpr void Validate(const Chain&) {
		Require<"FOC: Zero needs AbsoluteSensor or ResolverAngle">(Chain::template Has<AbsoluteSensor> || Chain::template Has<ResolverAngle>);
	}


	template<typename Chain, typename Bus>
	static constexpr void Init(const Chain& chain, Bus& bus) {
		using T = typename Chain::ValueType;
		const Config<T>& config = chain;
		if constexpr (Chain::template Has<AbsoluteSensor>) {
			AbsoluteSensor::SetZero(LoopAccess::template DataOf<AbsoluteSensor>(bus), config.value);
		} else {
			AbsoluteSensor::SetZero(LoopAccess::template DataOf<ResolverAngle>(bus), config.value);
		}
	}
};


}


template<typename Self>
struct AbsoluteSensorApi {
	// The pole pairs of the motor: electrical turns per mechanical turn.
	constexpr auto AbsoluteSensor(uint32 polePairs) const {
		const Self& self = static_cast<const Self&>(*this);
		Require<"FOC: AbsoluteSensor needs at least one pole pair">(polePairs >= 1);
		if constexpr (Self::template Has<Tag::AbsoluteSensor>) {
			Require<"FOC: AbsoluteSensor is given twice">(false);
			return self;
		} else {
			typename Tag::AbsoluteSensor::template Config<typename Self::ValueType> value;
			value.polePairs = polePairs;
			return self.template Add<Tag::AbsoluteSensor>(value);
		}
	}
};


template<typename Self>
struct ZeroOffsetApi {
	template<std::floating_point F>
	constexpr auto Zero(F turns) const {
		using T = typename Self::ValueType;
		const Self& self = static_cast<const Self&>(*this);
		double magnitude = static_cast<double>(turns < F(0) ? -turns : turns);
		Require<"FOC: Zero value is beyond the range of the number type">(magnitude <= NumberRange<T>::maxAbs);
		if constexpr (Self::template Has<Tag::ZeroOffset>) {
			Require<"FOC: Zero is given twice">(false);
			return self;
		} else {
			typename Tag::ZeroOffset::template Config<T> value;
			value.value = RealFrom<T>(turns);
			return self.template Add<Tag::ZeroOffset>(value);
		}
	}
};


template<typename Self, typename T>
struct AbsoluteSensorRuntime {
	// The mechanical angle of the shaft, in turns. The next Resolve reads it. A NaN or infinity makes that tick the zero vector.
	Self& SetMechanicalAngle(T turns) {
		Self& self = static_cast<Self&>(*this);
		LoopAccess::template DataOf<Tag::AbsoluteSensor>(self).mechanical = turns;
		return self;
	}
};


// The run-time setter of the zero offset. A value of the number type always fits it, so the value refused is one that
// is not a finite number: NaN or infinity give invalidParameter and keep the previous zero.
template<typename Self, typename T>
struct ZeroOffsetRuntime {
	ResultStatus SetZeroOffset(T turns) {
		if (turns - turns != T(0)) {
			return ResultStatus::invalidParameter;
		}
		if constexpr (Self::Config::template Has<Tag::AbsoluteSensor>) {
			Tag::AbsoluteSensor::SetZero(LoopAccess::template DataOf<Tag::AbsoluteSensor>(static_cast<Self&>(*this)), turns);
		} else {
			Tag::AbsoluteSensor::SetZero(LoopAccess::template DataOf<Tag::ResolverAngle>(static_cast<Self&>(*this)), turns);
		}
		return ResultStatus::ok;
	}
};


}
