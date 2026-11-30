#pragma once
#include <Utilities/CompileTime/Require.h>
#include <Utilities/Math/FOC/LoopBuilder.h>
#include <Utilities/Math/FOC/LoopState.h>
#include <Utilities/Math/FOC/MeasuredAngle.h>
#include <Utilities/Math/FOC/Modules/Outer/SpeedLoop.h>
#include <Utilities/Math/FOC/Modules/Outer/SpeedState.h>
#include <Utilities/Math/FOC/Modules/Torque/VoltageMode.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/PID/Controller.h>
#include <type_traits>


// The speed loop of the voltage torque path: a speed PI whose output is the q-axis voltage command of VoltageMode, per unit of the
// bus. The speed is measured as in SpeedLoop (SpeedState.h), so the reference is in turns per second and the controller runs once
// per period of `ratio` ticks. The command given with VoltageMode's SetCommand is not used: the controller's output replaces it.
//
// It is a servo loop without a current loop: the speed error sets the voltage, and the modulator turns it into duties.
namespace FOC {


namespace Tag {


struct SpeedScale;


}


template<typename Self>
struct SpeedScaleApi;


namespace Tag {


struct SpeedScale : ModuleTag<Role::loops, SpeedScale> {
	// The build-time values: the number of ticks in a speed period.
	template<RealType T>
	struct Config {
		uint32 ratio = 1;
	};


	template<typename Self>
	using Builder = SpeedScaleApi<Self>;
};


// The voltage speed loop with its controller type, a parameter of the module, as SpeedLoopOf.
template<typename PidType>
struct SpeedScaleOf : SpeedScale {
	using Controller = PidType;


	template<RealType T, typename Chain>
	struct Data : SpeedState<T, PidType> {
	};


	template<typename Self, typename T>
	using Runtime = SpeedRuntime<Self, T, SpeedScaleOf>;


	template<typename Chain>
	static constexpr void Validate(const Chain&) {
		Require<"FOC: SpeedScale needs VoltageMode">(Chain::template Has<Tag::VoltageMode>);
		Require<"FOC: SpeedScale needs a fixed-rate controller">(PidType::FixedRate() > 0);
	}


	// At the end of a period the controller runs on the measured speed, and its output is the voltage command.
	template<typename Chain, typename Bus>
	static constexpr void Step(const Chain& chain, LoopState<typename Chain::ValueType>& state, Bus& bus) {
		using T = typename Chain::ValueType;
		const Config<T>& config = chain;
		Data<T, Chain>& data = LoopAccess::template DataOf<SpeedScaleOf>(bus);
		if (!data.measure.Measure(MeasuredAngle<Chain>(state, bus), config.ratio)) {
			return;
		}
		data.controller.SetReference(data.reference).SetFeedback(data.measure.speed).Resolve();
		typename Chain::template Found<Tag::VoltageMode>::template Data<T, Chain>& voltage =
			LoopAccess::template DataOf<typename Chain::template Found<Tag::VoltageMode>>(bus);
		voltage.command = data.controller.Get();
	}


	template<typename Bus>
	static constexpr void Reset(Bus& bus) {
		LoopAccess::template DataOf<SpeedScaleOf>(bus).Reset();
	}


	// Called when the loop starts after Stop: the first tick after it has no previous angle, so it has no speed.
	template<typename Bus>
	static constexpr void Restart(Bus& bus) {
		LoopAccess::template DataOf<SpeedScaleOf>(bus).measure.Restart();
	}


	// A tick that does not step the loop drops the angle it last measured: the first finite tick after it has no speed.
	template<typename Bus>
	static constexpr void Halt(Bus& bus) {
		Restart(bus);
	}
};


}


// The builder method of the voltage speed loop.
template<typename Self>
struct SpeedScaleApi {
	template<typename PidType>
	constexpr auto SpeedScale(uint32 ratio) const {
		const Self& self = static_cast<const Self&>(*this);
		Require<"FOC: SpeedScale needs at least one tick in a period">(ratio >= 1);
		// A period's sum is at most half a turn per tick, so the period must fit the number type.
		Require<"FOC: a speed period is beyond the range of the number type">(
			static_cast<double>(ratio) * 0.5 <= NumberRange<typename Self::ValueType>::maxAbs);
		Require<"FOC: the speed controller is not cyclic">(!PidType::template Has<PID::Tag::CyclicInput>);
		Require<"FOC: the speed controller has the number type of the loop">(
			std::is_same_v<typename PidType::Type, typename Self::ValueType>);
		if constexpr (Self::template Has<Tag::SpeedScale>) {
			Require<"FOC: SpeedScale is given twice">(false);
			return self;
		} else {
			Require<"FOC: one speed module: SpeedLoop or SpeedScale">(!Self::template Has<Tag::SpeedLoop>);
			using Module = Tag::SpeedScaleOf<PidType>;
			typename Module::template Config<typename Self::ValueType> value;
			value.ratio = ratio;
			return self.template Add<Module>(value);
		}
	}
};


}
