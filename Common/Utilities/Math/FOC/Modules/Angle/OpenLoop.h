#pragma once
#include <Utilities/Math/FOC/LoopBuilder.h>
#include <Utilities/Math/FOC/LoopState.h>
#include <Utilities/Math/FOC/Modules/Angle/AbsoluteSensor.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/NumberRange.h>
#include <Utilities/Result/ResultStatus.h>


// Electrical angle of an open loop: the angle advances by f / fs turns per tick, where f is the electrical frequency in turns per
// second and fs is the sample rate of the loop, and it wraps in [0, 1). The increment is computed when the frequency is set, in
// SetupReal, and reduced to [0, 1) before it is rounded to the number type. The reduction keeps the angle after N ticks equal to
// N f / fs modulo 1; the rounding of the increment is the only error, and it repeats on every tick. A frequency change takes effect
// on the next tick, and the angle is kept across it.
namespace FOC {


namespace Tag {


struct OpenLoop;


}


// The builder method of the open loop.
template<typename Self>
struct OpenLoopApi;


// The run-time setter of the frequency.
template<typename Self, typename T>
struct OpenLoopRuntime;


namespace Tag {


struct OpenLoop : ModuleTag<Role::angleSource, OpenLoop> {
	// The build-time values: the sample rate of the loop in Hz (the rate of the ticks that call Resolve).
	template<RealType T>
	struct Config {
		uint32 sampleRate = 1;
	};


	// The run-time values: the sample rate, the increment per tick in [0, 1), and the angle in [0, 1).
	template<RealType T, typename Chain>
	struct Data {
		uint32 sampleRate = 1;
		T increment = T(0);
		T angle = T(0);
	};


	template<typename Self>
	using Builder = OpenLoopApi<Self>;


	template<typename Self, typename T>
	using Runtime = OpenLoopRuntime<Self, T>;


	template<typename Chain, typename Bus>
	static constexpr void Init(const Chain& chain, Bus& bus) {
		using T = typename Chain::ValueType;
		const Config<T>& config = chain;
		Data<T, Chain>& data = LoopAccess::template DataOf<OpenLoop>(bus);
		data.sampleRate = config.sampleRate;
	}


	// The angle advances by the increment, and the sum is reduced to [0, 1). The sum of two values in [0, 1) is below 2, so an IQ
	// sum does not leave its range.
	template<typename Chain, typename Bus>
	static constexpr void Step(const Chain&, LoopState<typename Chain::ValueType>& state, Bus& bus) {
		using T = typename Chain::ValueType;
		Data<T, Chain>& data = LoopAccess::template DataOf<OpenLoop>(bus);
		data.angle = AbsoluteSensor::Fraction<T>(data.angle + data.increment);
		state.theta = data.angle;
	}


	// The frequency and the angle go back to zero; the sample rate is kept.
	template<typename Bus>
	static constexpr void Reset(Bus& bus) {
		using T = typename Bus::ValueType;
		Data<T, typename Bus::Config>& data = LoopAccess::template DataOf<OpenLoop>(bus);
		data.increment = T(0);
		data.angle = T(0);
	}
};


}


template<typename Self>
struct OpenLoopApi {
	// The sample rate of the loop in Hz, at least 1. Its ticks advance the angle by the frequency over this rate.
	constexpr auto OpenLoop(uint32 sampleRate) const {
		const Self& self = static_cast<const Self&>(*this);
		Require<"FOC: OpenLoop needs a sample rate of at least 1 Hz">(sampleRate >= 1);
		if constexpr (Self::template Has<Tag::OpenLoop>) {
			Require<"FOC: OpenLoop is given twice">(false);
			return self;
		} else {
			typename Tag::OpenLoop::template Config<typename Self::ValueType> value;
			value.sampleRate = sampleRate;
			return self.template Add<Tag::OpenLoop>(value);
		}
	}
};


// The frequency in turns per second. A NaN or infinity is refused with invalidParameter, and a frequency whose increment per tick is
// not in the range of the number type is refused with outOfRange; a refused value keeps the previous frequency.
template<typename Self, typename T>
struct OpenLoopRuntime {
	ResultStatus SetFrequency(T turnsPerSecond) {
		using R = SetupReal<T>;
		Self& self = static_cast<Self&>(*this);
		R frequency = static_cast<R>(turnsPerSecond);
		if (frequency - frequency != R(0)) {
			return ResultStatus::invalidParameter;
		}
		Tag::OpenLoop::Data<T, typename Self::Config>& data = LoopAccess::template DataOf<Tag::OpenLoop>(self);
		R perTick = frequency / static_cast<R>(data.sampleRate);
		R magnitude = perTick < R(0) ? -perTick : perTick;
		if (static_cast<double>(magnitude) >= NumberRange<T>::maxAbs) {
			return ResultStatus::outOfRange;
		}
		data.increment = Tag::AbsoluteSensor::Fraction<T>(RealFrom<T>(perTick));
		return ResultStatus::ok;
	}
};


}
