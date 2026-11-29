#pragma once
#include <Utilities/Math/FOC/LoopBuilder.h>
#include <Utilities/Math/FOC/LoopState.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/NumberRange.h>
#include <Utilities/Result/ResultStatus.h>
#include <cmath>
#include <concepts>


// Electrical angle from an absolute sensor of the mechanical angle, in turns. theta = wrap((mechanical - zero) * pole pairs).
// The wrap is x - floor(x) for float and the low bits of the raw value for IQ (2^32 is the period of the raw value's fraction).
// For IQ the product is exact up to the range of the number type, so the pole pairs must be below 2^(31 - Q).
//
// The zero offset is given to the builder (Zero, the initial value) and can be changed while the loop runs (SetZeroOffset). The
// zero is a field of this module's data, and it exists only in a loop that has Zero: a loop without it carries no zero field.
namespace FOC {


// The zero field of the sensor data: present when the loop has Zero, absent otherwise.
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


}


// The builder methods of the angle source.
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
};


// The run-time setters of the angle source.
template<typename Self, typename T>
struct AbsoluteSensorRuntime {
	// The mechanical angle of the shaft, in turns. The next Resolve reads it.
	Self& SetMechanicalAngle(T turns) {
		Self& self = static_cast<Self&>(*this);
		LoopAccess::State(self).mechanical = turns;
		return self;
	}
};


// The builder method of the zero offset. The value is the initial zero; SetZeroOffset changes it.
template<typename Self>
struct ZeroOffsetApi {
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


namespace Tag {


struct AbsoluteSensor : ModuleTag<Role::angleSource, AbsoluteSensor> {
	// The run-time values of the sensor: the zero, when the loop has Zero.
	template<RealType T, typename Config>
	struct Data : ZeroField<T, Config::template Has<ZeroOffset>> {
	};


	// The zero field of the data, if the loop has one.
	template<RealType T>
	static constexpr void SetZero(ZeroField<T, true>& field, T turns) {
		field.zeroOffset = turns;
	}


	template<RealType T>
	static constexpr void SetZero(ZeroField<T, false>&, T) {
	}


	template<RealType T, typename Storage>
	static constexpr void Init(const Settings<T>& settings, Storage& storage) {
		SetZero(storage, settings.zeroOffset);
	}


	template<RealType T>
	static constexpr T ZeroOf(const ZeroField<T, true>& field) {
		return field.zeroOffset;
	}


	template<RealType T>
	static constexpr T ZeroOf(const ZeroField<T, false>&) {
		return T(0);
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


	// The mechanical turns are reduced to a turn first, so a multi-turn angle keeps its fraction in IQ (the product with the pole
	// pairs would leave the range of the type); the electrical product is then reduced again.
	template<RealType T, typename Storage>
	static constexpr void Step(const Settings<T>& settings, LoopState<T>& state, Storage& storage) {
		T mechanicalTurn = Fraction<T>(state.mechanical - ZeroOf<T>(storage));
		state.theta = Fraction<T>(mechanicalTurn * settings.polePairs);
	}


	template<typename Config>
	static constexpr void Validate(const Config& config) {
		using T = typename Config::ValueType;
		if constexpr (IQType<T>) {
			Require<"FOC: AbsoluteSensor pole pairs must be below 2^(31 - Q)">(config.settings.polePairs < (uint32(1) << (31 - T::q)));
		}
	}


	template<typename Self>
	using Builder = AbsoluteSensorApi<Self>;


	template<typename Self, typename T>
	using Runtime = AbsoluteSensorRuntime<Self, T>;
};


}


// The run-time setter of the zero offset. A value of the number type always fits it, so the value refused (rule R1) is one that
// is not a finite number: NaN or infinity give invalidParameter and keep the previous zero.
template<typename Self, typename T>
struct ZeroOffsetRuntime {
	ResultStatus SetZeroOffset(T turns) {
		if (turns - turns != T(0)) {
			return ResultStatus::invalidParameter;
		}
		Tag::AbsoluteSensor::SetZero(LoopAccess::DataOf<Tag::AbsoluteSensor>(static_cast<Self&>(*this)), turns);
		return ResultStatus::ok;
	}
};


namespace Tag {


// The zero offset of the sensor. It is set with the sensor and needs it. Its value is the zero field of the sensor's data.
struct ZeroOffset : ModuleTag<Role::option, ZeroOffset> {
	template<typename Config>
	static constexpr void Validate(const Config& config) {
		Require<"FOC: Zero needs AbsoluteSensor">(config.template Has<AbsoluteSensor>);
	}


	template<typename Self>
	using Builder = ZeroOffsetApi<Self>;


	template<typename Self, typename T>
	using Runtime = ZeroOffsetRuntime<Self, T>;
};


}


}
