#pragma once
#include <Utilities/Math/FOC/LoopBuilder.h>
#include <Utilities/Math/FOC/LoopState.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Result/ResultStatus.h>


// Electrical angle of an open loop, from a 32-bit phase accumulator: one electrical turn is 2^32 units. The frequency sets the
// increment per tick, round(f / fs * 2^32), in SetupReal when the frequency is set; each tick adds it to the phase with the natural
// wrap of the 32-bit sum. The phase therefore has no drift: after N ticks it is N times the increment modulo 2^32. The angle of the
// number type is formed from the phase on each tick: an IQ<Q> takes the top Q bits (a truncation, below 2^-Q turn); a float or double
// takes the phase times 2^-32 (a float rounds the phase to 24 bits, at most 2^-25 turn).
// The frequency resolution is fs / 2^32 Hz: one unit of the increment. A frequency change takes effect on the next tick, and the phase
// is kept across it.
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
	static constexpr bool startSource = true;


	// The build-time values: the sample rate of the loop in Hz (the rate of the ticks that call Resolve).
	template<RealType T>
	struct Config {
		uint32 sampleRate = 1;
	};


	// The run-time values: the sample rate, the increment per tick in units of 2^-32 turn, and the phase in the same units. With a
	// handover the angle is also the field of the source (AngleField).
	template<RealType T, typename Chain>
	struct Data : AngleField<T, Chain::template Has<Tag::Handover>> {
		uint32 sampleRate = 1;
		uint32 increment = 0;
		uint32 phase = 0;
	};


	template<typename Self>
	using Builder = OpenLoopApi<Self>;


	template<typename Self, typename T>
	using Runtime = OpenLoopRuntime<Self, T>;


	// The angle of the number type from the phase: an IQ keeps the top Q bits of the phase, a float or double scales it by 2^-32.
	template<RealType T>
	static constexpr T Turns(uint32 phase) {
		if constexpr (IQType<T>) {
			return T::FromRaw(static_cast<int32>(phase >> (32 - T::q)));
		} else {
			// A float rounds a phase near the top of the range up to 2^32, which is the angle 1.0: that turn is the angle 0, as the
			// Fraction of AbsoluteSensor gives it. A double is exact here and never reaches 1.0.
			T turns = static_cast<T>(phase) * static_cast<T>(1.0 / 4294967296.0);
			return turns >= T(1) ? T(0) : turns;
		}
	}


	template<typename Chain, typename Bus>
	static constexpr void Init(const Chain& chain, Bus& bus) {
		using T = typename Chain::ValueType;
		const Config<T>& config = chain;
		Data<T, Chain>& data = LoopAccess::template DataOf<OpenLoop>(bus);
		data.sampleRate = config.sampleRate;
	}


	// The phase advances by the increment; the 32-bit sum wraps, which is the modulo of one turn.
	template<typename Chain, typename Bus>
	static constexpr void Step(const Chain&, LoopState<typename Chain::ValueType>& state, Bus& bus) {
		using T = typename Chain::ValueType;
		Data<T, Chain>& data = LoopAccess::template DataOf<OpenLoop>(bus);
		data.phase += data.increment;
		T turns = Turns<T>(data.phase);
		if constexpr (Chain::template Has<Tag::Handover>) {
			data.angle = turns;
		} else {
			state.theta = turns;
		}
	}


	// The frequency and the phase go back to zero; the sample rate is kept.
	template<typename Bus>
	static constexpr void Reset(Bus& bus) {
		using T = typename Bus::ValueType;
		Data<T, typename Bus::Config>& data = LoopAccess::template DataOf<OpenLoop>(bus);
		data.increment = 0;
		data.phase = 0;
	}
};


}


template<typename Self>
struct OpenLoopApi {
	// The sample rate of the loop in Hz, at least 1. Its ticks advance the phase by the frequency over this rate.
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


// The increment per tick, in units of 2^-32 turn, of a frequency given in turns per tick (already divided by the sample rate). A
// magnitude of 0.5 turn per tick or more is refused with outOfRange, since its increment is 2^31 units or more; the increment is
// not changed on a refusal.
template<RealType T>
ResultStatus OpenLoopIncrement(SetupReal<T> perTick, uint32& increment) {
	using R = SetupReal<T>;
	R magnitude = perTick < R(0) ? -perTick : perTick;
	if (magnitude >= R(0.5)) {
		return ResultStatus::outOfRange;
	}
	// Below 0.5 turn per tick the units are below 2^31 in magnitude, so the truncation to int32 is defined for either type. The
	// rounding half away from zero is the remainder's test: a remainder of 1/2 or more adds one (or subtracts one for a negative
	// count). The sum is modulo 2^32, so a value just below 2^31 rounds to 2^31, the half turn of both signs. No float to 64-bit
	// conversion is used: on the targets that have none in hardware, it is a double routine.
	R units = perTick * R(4294967296.0);
	int32 truncated = static_cast<int32>(units);
	R remainder = units - static_cast<R>(truncated);
	uint32 rounded = static_cast<uint32>(truncated);
	if (remainder >= R(0.5)) {
		rounded += 1u;
	} else if (remainder <= R(-0.5)) {
		rounded -= 1u;
	}
	increment = rounded;
	return ResultStatus::ok;
}


// The frequency in turns per second. A NaN or infinity is refused with invalidParameter; a frequency of 0.5 turn per tick or more
// (|f / fs| >= 0.5) is refused with outOfRange, since its increment is 2^31 units or more. A refused value keeps the previous frequency.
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
		uint32 increment = 0;
		ResultStatus status = OpenLoopIncrement<T>(perTick, increment);
		if (status != ResultStatus::ok) {
			return status;
		}
		data.increment = increment;
		return ResultStatus::ok;
	}
};


}
