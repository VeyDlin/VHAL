#pragma once
#include <Utilities/CompileTime/Require.h>
#include <Utilities/Math/FOC/LoopBuilder.h>
#include <Utilities/Math/FOC/LoopState.h>
#include <Utilities/Math/FOC/Modules/Angle/AbsoluteSensor.h>
#include <Utilities/Math/FOC/Modules/Angle/ResolverAngle.h>
#include <Utilities/Math/FOC/Modules/Outer/SpeedLoop.h>
#include <Utilities/Math/FOC/Modules/Outer/SpeedScale.h>
#include <Utilities/Math/FOC/Modules/Outer/SpeedState.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/PID/Controller.h>
#include <Utilities/Result/ResultStatus.h>
#include <concepts>
#include <cstdint>
#include <type_traits>


// The position loop: a position PI whose output is the speed reference of SpeedLoop or SpeedScale. The mechanical angle is read
// from the absolute source of the loop (AbsoluteSensor or ResolverAngle) at every tick, and the controller runs once per `ratio`
// ticks.
//
// Two forms, chosen by the controller's type. With CyclicInput on the controller, the feedback is the single-turn mechanical angle in
// [0, 1) and the controller takes the short way across the turn, so the reference is in [0, 1) too (a servo loop of this form). Without it,
// the feedback is the multi-turn position: a count of whole turns, kept as an integer, plus the fraction of the turn. The count
// advances when the fraction wraps, so a shaft that turns more than once is followed.
//
// The output is the speed reference of the speed loop it feeds, in the unit of that loop's SetSpeedReference (turns per second; for
// SpeedLoop, electrical turns per second). For an IQ the multi-turn count is limited to the whole turns the number type holds; past
// that limit the count stops and the tick gives the zero vector. The check is made at each tick, so the zero vector comes one tick
// after the count reaches the limit (the duties of that tick are computed from the value before it).
namespace FOC {


namespace Tag {


struct Position;


}


template<typename Self>
struct PositionApi;


template<typename Self, typename T, typename Module>
struct PositionRuntime;


// The state of the measurement and the controller of the position loop, held by the module's data.
template<RealType T, typename PidType>
struct PositionState {
	PidType controller;
	T reference = T(0);
	T fraction = T(0);
	T previousFraction = T(0);
	int32 count = 0;
	uint32 counter = 0;
	bool primed = false;
	bool overflow = false;
	ResultStatus speedStatus = ResultStatus::ok;


	// One tick: the fraction of the mechanical angle, and the whole turns counted from its wraps. A count at the limit of an IQ sets
	// overflow.
	void Measure(T mechanical, int32 limit) {
		T current = Tag::AbsoluteSensor::Fraction<T>(mechanical);
		if (!primed) {
			primed = true;
		} else {
			T change = current - previousFraction;
			if (change > T(0.5)) {
				count--;
			} else if (change < T(-0.5)) {
				count++;
			}
		}
		previousFraction = current;
		fraction = current;
		overflow = count >= limit || count <= -limit;
	}


	void Reset() {
		controller.Reset();
		reference = T(0);
		fraction = T(0);
		previousFraction = T(0);
		count = 0;
		counter = 0;
		primed = false;
		overflow = false;
		speedStatus = ResultStatus::ok;
	}
};


namespace Tag {


struct Position : ModuleTag<Role::loops, Position> {
	// The build-time values: the number of ticks in a position period.
	template<RealType T>
	struct Config {
		uint32 ratio = 1;
	};


	template<typename Self>
	using Builder = PositionApi<Self>;
};


// The position loop with its controller type, a parameter of the module.
template<typename PidType>
struct PositionOf : Position {
	using Controller = PidType;


	template<RealType T, typename Chain>
	struct Data : PositionState<T, PidType> {
	};


	template<typename Self, typename T>
	using Runtime = PositionRuntime<Self, T, PositionOf>;


	// True for the single-turn form: the controller has CyclicInput.
	static constexpr bool cyclic = PidType::template Has<PID::Tag::CyclicInput>;


	template<typename Chain>
	static constexpr void Validate(const Chain&) {
		Require<"FOC: Position needs AbsoluteSensor or ResolverAngle">(
			Chain::template Has<AbsoluteSensor> || Chain::template Has<ResolverAngle>);
		Require<"FOC: Position needs SpeedLoop or SpeedScale">(Chain::template Has<SpeedLoop> || Chain::template Has<SpeedScale>);
		Require<"FOC: Position needs a fixed-rate controller">(PidType::FixedRate() > 0);
	}


	// The speed reference module of the chain: the speed loop, or the voltage speed loop.
	template<typename Chain>
	using SpeedOf = std::conditional_t<Chain::template Has<SpeedLoop>,
		typename Chain::template Found<SpeedLoop>,
		typename Chain::template Found<SpeedScale>>;


	// The count limit of the multi-turn form: the whole turns the number type holds, less one. A float has no such limit.
	template<RealType T>
	static constexpr int32 CountLimit() {
		if constexpr (IQType<T>) {
			return (int32(1) << (31 - T::q)) - 1;
		} else {
			return 0x7FFFFFFF;
		}
	}


	// The whole turns of a count, as the number type.
	template<RealType T>
	static constexpr T WholeTurns(int32 count) {
		if constexpr (IQType<T>) {
			return T::FromWide(static_cast<int64>(count) * static_cast<int64>(T::one));
		} else {
			return static_cast<T>(count);
		}
	}


	// The pole pairs of the absolute source of the loop: the electrical turns per mechanical turn.
	template<RealType T, typename Chain>
	static constexpr uint32 PolePairsOf(const Chain& chain) {
		if constexpr (Chain::template Has<AbsoluteSensor>) {
			const typename AbsoluteSensor::template Config<T>& source = chain;
			return source.polePairs;
		} else {
			const typename ResolverAngle::template Config<T>& source = chain;
			return source.polePairs;
		}
	}


	// Reads the position, runs the controller at the end of a period, and writes the speed reference of the speed module.
	template<typename Chain, typename Bus>
	static constexpr void Step(const Chain& chain, LoopState<typename Chain::ValueType>&, Bus& bus) {
		using T = typename Chain::ValueType;
		const Config<T>& config = chain;
		Data<T, Chain>& data = LoopAccess::template DataOf<PositionOf>(bus);
		T mechanical = T(0);
		if constexpr (Chain::template Has<AbsoluteSensor>) {
			mechanical = LoopAccess::template DataOf<AbsoluteSensor>(bus).mechanical;
		} else {
			mechanical = LoopAccess::template DataOf<ResolverAngle>(bus).mechanical;
		}
		data.Measure(mechanical, CountLimit<T>());

		data.counter++;
		if (data.counter < config.ratio) {
			return;
		}
		data.counter = 0;
		if (data.overflow) {
			data.speedStatus = ResultStatus::outOfRange;
			return;
		}

		T feedback = data.fraction;
		if constexpr (!cyclic) {
			feedback = WholeTurns<T>(data.count) + data.fraction;
		}
		data.controller.SetReference(data.reference).SetFeedback(feedback).Resolve();

		using Speed = SpeedOf<Chain>;
		typename Speed::template Data<T, Chain>& speed = LoopAccess::template DataOf<Speed>(bus);
		// The output is in mechanical turns per second; the speed reference is electrical, so the output is multiplied by the pole pairs
		// before it is divided by the rate of the speed controller.
		data.speedStatus = ScaledOverRate<T>(speed.reference, data.controller.Get(), PolePairsOf<T>(chain), Speed::Controller::FixedRate());
	}


	// The loop refuses an IQ whose count is at its limit: the tick then gives the zero vector (the check is the previous tick's).
	template<typename Bus>
	static constexpr bool Finite(Bus& bus) {
		return !LoopAccess::template DataOf<PositionOf>(bus).overflow;
	}


	template<typename Bus>
	static constexpr void Reset(Bus& bus) {
		LoopAccess::template DataOf<PositionOf>(bus).Reset();
	}
};


}


// The builder method of the position loop.
template<typename Self>
struct PositionApi {
	template<typename PidType>
	constexpr auto Position(uint32 ratio) const {
		const Self& self = static_cast<const Self&>(*this);
		Require<"FOC: Position needs at least one tick in a period">(ratio >= 1);
		Require<"FOC: the position controller has the number type of the loop">(
			std::is_same_v<typename PidType::Type, typename Self::ValueType>);
		if constexpr (Self::template Has<Tag::Position>) {
			Require<"FOC: Position is given twice">(false);
			return self;
		} else {
			using Module = Tag::PositionOf<PidType>;
			typename Module::template Config<typename Self::ValueType> value;
			value.ratio = ratio;
			return self.template Add<Module>(value);
		}
	}
};


// The run-time setter of the position reference. With CyclicInput the reference is in [0, 1) turns.
template<typename Self, typename T, typename Module>
struct PositionRuntime {
	template<typename F>
	requires PID::SetterValue<F, T>
	ResultStatus SetPositionReference(F turns) {
		Self& self = static_cast<Self&>(*this);
		typename Module::template Data<T, typename Self::Config>& data = LoopAccess::template DataOf<Module>(self);
		// NaN is tested on the value as given: an IQ has no NaN, so the converted value would not show it.
		if constexpr (std::floating_point<F>) {
			if (turns - turns != F(0)) {
				return ResultStatus::invalidParameter;
			}
		}
		if (!PID::ValueFits<T>(turns)) {
			return ResultStatus::outOfRange;
		}
		T value = PID::ToNumber<T>(turns);
		if constexpr (Module::cyclic) {
			if (value < T(0) || value >= T(1)) {
				return ResultStatus::invalidParameter;
			}
		}
		data.reference = value;
		return ResultStatus::ok;
	}


	// The status of the last period of the position. A speed reference it refused (outOfRange: the electrical speed does not fit the
	// number type; invalidParameter: NaN) is not written, and an IQ count at its limit (outOfRange) skips the period; the status says so.
	// It is ok before the first period.
	ResultStatus SpeedReferenceStatus() {
		Self& self = static_cast<Self&>(*this);
		return LoopAccess::template DataOf<Module>(self).speedStatus;
	}
};


}
