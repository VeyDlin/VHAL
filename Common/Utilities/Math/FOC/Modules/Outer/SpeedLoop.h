#pragma once
#include <Utilities/CompileTime/Require.h>
#include <Utilities/Math/FOC/LoopBuilder.h>
#include <Utilities/Math/FOC/LoopState.h>
#include <Utilities/Math/FOC/MeasuredAngle.h>
#include <Utilities/Math/FOC/Modules/Angle/Handover.h>
#include <Utilities/Math/FOC/Modules/Outer/SpeedState.h>
#include <Utilities/Math/FOC/Modules/Torque/CurrentLoop.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/PID/Controller.h>
#include <Utilities/Result/ResultStatus.h>
#include <type_traits>


// The speed loop of a current torque path: a speed PI whose output is the q-axis current reference of CurrentLoop. The speed is
// the electrical angle change of the ticks, summed over a period of `ratio` ticks (SpeedMeasure.h); the controller runs once per
// period, so the period is the controller's FixedRate, and the loop's tick rate is that rate times ratio.
//
// The units are turns per period, so the gains are per unit of current per turn of the period, and the controller's output is the
// per-unit iq reference. SetSpeedReference takes turns per second and converts it once, by the controller's FixedRate. GetSpeed
// returns the measured speed in turns per period: its turns per second are GetSpeed() times the FixedRate. The period unit is kept
// for every number type, because an IQ<24> cannot hold a speed of thousands of turns per second.
//
// The controller is a PID::Controller of a fixed rate, configured in its own builder lambda with the number type of the loop. The
// speed loop runs before CurrentLoop in each tick, and it sets the iq reference that CurrentLoop reads in the same tick. The
// reference given with CurrentLoop's SetCurrentReference is overwritten by it.
namespace FOC {


namespace Tag {


struct SpeedLoop;
struct SpeedScale;


}


template<typename Self>
struct SpeedLoopApi;


template<typename Self, typename T, typename Module>
struct SpeedRuntime;


namespace Tag {


struct SpeedLoop : ModuleTag<Role::loops, SpeedLoop> {
	// The build-time values: the number of ticks in a speed period.
	template<RealType T>
	struct Config {
		uint32 ratio = 1;
	};


	template<typename Self>
	using Builder = SpeedLoopApi<Self>;
};


// The speed loop with its controller type, a parameter of the module: SpeedLoop<PidController>(ratio) adds SpeedLoopOf<PidController>, which derives
// from Tag::SpeedLoop, so a loop has at most one speed module (SpeedLoop or SpeedScale).
template<typename PidType>
struct SpeedLoopOf : SpeedLoop {
	using Controller = PidType;


	template<RealType T, typename Chain>
	struct Data : SpeedState<T, PidType> {
	};


	template<typename Self, typename T>
	using Runtime = SpeedRuntime<Self, T, SpeedLoopOf>;


	template<typename Chain>
	static constexpr void Validate(const Chain&) {
		Require<"FOC: SpeedLoop needs CurrentLoop">(Chain::template Has<Tag::CurrentLoop>);
		Require<"FOC: SpeedLoop needs a fixed-rate controller">(PidType::FixedRate() > 0);
	}


	// The speed of the tick: at the end of a period the controller runs on the measured speed, and its output is the iq reference.
	template<typename Chain, typename Bus>
	static constexpr void Step(const Chain& chain, LoopState<typename Chain::ValueType>& state, Bus& bus) {
		using T = typename Chain::ValueType;
		const Config<T>& config = chain;
		Data<T, Chain>& data = LoopAccess::template DataOf<SpeedLoopOf>(bus);
		bool ended = data.measure.Measure(MeasuredAngle<Chain>(state, bus), config.ratio);
		typename Chain::template Found<Tag::CurrentLoop>::template Data<T, Chain>& current =
			LoopAccess::template DataOf<typename Chain::template Found<Tag::CurrentLoop>>(bus);
		if constexpr (Chain::template Has<Tag::Handover>) {
			typename Tag::Handover::template Data<T, Chain>& handover = LoopAccess::template DataOf<Tag::Handover>(bus);
			if (handover.holdIq) {
				// The handover holds the iq at the start current. The controller does not run while it holds, but its tracking follows
				// the held value. At the first period end after the join starts, the tracking is still on for the one run, so the output
				// is the held iq; then the tracking is released and the loop takes the iq.
				data.controller.SetTracking(true, handover.heldCurrent);
				if (!ended || (handover.phase != HandoverPhase::joining && handover.phase != HandoverPhase::running)) {
					return;
				}
				data.controller.SetReference(data.reference).SetFeedback(data.measure.speed).Resolve();
				data.controller.SetTracking(false, T(0));
				handover.holdIq = false;
				current.iqReference = data.controller.Get();
				return;
			}
		}
		if (!ended) {
			return;
		}
		data.controller.SetReference(data.reference).SetFeedback(data.measure.speed).Resolve();
		current.iqReference = data.controller.Get();
	}


	template<typename Bus>
	static constexpr void Reset(Bus& bus) {
		LoopAccess::template DataOf<SpeedLoopOf>(bus).Reset();
	}


	// Called when the loop starts after Stop: the first tick after it has no previous angle, so it has no speed.
	template<typename Bus>
	static constexpr void Restart(Bus& bus) {
		LoopAccess::template DataOf<SpeedLoopOf>(bus).measure.Restart();
	}


	// A tick that does not step the loop drops the angle it last measured: the first finite tick after it has no speed.
	template<typename Bus>
	static constexpr void Halt(Bus& bus) {
		Restart(bus);
	}
};


}


// The builder method of the speed loop. The controller is a PID::Controller of the loop's number type with a fixed rate.
template<typename Self>
struct SpeedLoopApi {
	template<typename PidType>
	constexpr auto SpeedLoop(uint32 ratio) const {
		const Self& self = static_cast<const Self&>(*this);
		Require<"FOC: SpeedLoop needs at least one tick in a period">(ratio >= 1);
		// A period's sum is at most half a turn per tick, so the period must fit the number type.
		Require<"FOC: a speed period is beyond the range of the number type">(
			static_cast<double>(ratio) * 0.5 <= NumberRange<typename Self::ValueType>::maxAbs);
		Require<"FOC: the speed controller is not cyclic">(!PidType::template Has<PID::Tag::CyclicInput>);
		Require<"FOC: the speed controller has the number type of the loop">(
			std::is_same_v<typename PidType::Type, typename Self::ValueType>);
		if constexpr (Self::template Has<Tag::SpeedLoop>) {
			Require<"FOC: SpeedLoop is given twice">(false);
			return self;
		} else {
			Require<"FOC: one speed module: SpeedLoop or SpeedScale">(!Self::template Has<Tag::SpeedScale>);
			using Module = Tag::SpeedLoopOf<PidType>;
			typename Module::template Config<typename Self::ValueType> value;
			value.ratio = ratio;
			return self.template Add<Module>(value);
		}
	}
};


// The run-time methods of the speed loop: the reference in turns per second, and the measured speed.
template<typename Self, typename T, typename Module>
struct SpeedRuntime {
	// The speed reference in turns per second. A value beyond the range of the number type, or NaN or infinity, is refused and the
	// previous reference is kept.
	template<typename F>
	requires PID::SetterValue<F, T>
	ResultStatus SetSpeedReference(F turnsPerSecond) {
		Self& self = static_cast<Self&>(*this);
		typename Module::template Data<T, typename Self::Config>& data = LoopAccess::template DataOf<Module>(self);
		return FOC::SetSpeedReference<T>(data.reference, turnsPerSecond, Module::Controller::FixedRate());
	}


	// The measured speed of the last period, in turns per period.
	T GetSpeed() {
		Self& self = static_cast<Self&>(*this);
		return LoopAccess::template DataOf<Module>(self).measure.speed;
	}
};


}
