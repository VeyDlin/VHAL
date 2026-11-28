#pragma once
#include <Utilities/Math/FOC/LoopBuilder.h>
#include <Utilities/Math/FOC/LoopState.h>
#include <Utilities/Math/FOC/Modules/Angle/AbsoluteSensor.h>
#include <Utilities/Math/FOC/Modules/Modulation/SinePwm.h>
#include <Utilities/Math/FOC/Modules/Option/FastTrig.h>
#include <Utilities/Math/FOC/Modules/Torque/VoltageMode.h>


// A field oriented loop whose modules are chosen by its configuration (FOC::LoopBuilder). Loop<Make> takes a function that
// returns the builder: Loop<+[] { return FOC::LoopBuilder<float>().AbsoluteSensor(4).VoltageMode().SinePwm(); }>. A module that
// is not in the builder has no code, no field and no setter.
//
// Registration: a module adds its Api template to Apis (the methods of the builder) and its Step to Resolve (the tick). Those are
// the only lines of this file that name a module.
namespace FOC {


// The method sets of the modules. The builder derives from Apis<Self>.
template<typename Self>
struct Apis : AbsoluteSensorApi<Self>, VoltageModeApi<Self>, SinePwmApi<Self>, FastTrigApi<Self> {
};


template<typename Config>
concept AbsoluteSensorPresent = Config::template Has<Tag::AbsoluteSensor>;


template<auto (*Make)()>
class Loop {
public:
	using Config = decltype(Make());
	using ValueType = typename Config::ValueType;
	using Out = LoopOut<ValueType>;


	// The rules are checked when the loop is instantiated: a refused configuration does not compile.
	static_assert(Make().Check(), "FOC: the configuration is refused");


private:
	static constexpr Settings<ValueType> settings = Make().settings;
	LoopState<ValueType> state;


public:
	constexpr Loop() = default;


	// The mechanical angle of the shaft, in turns. It is read by the angle source.
	Loop& SetMechanicalAngle(ValueType turns) requires AbsoluteSensorPresent<Config> {
		state.mechanical = turns;
		return *this;
	}


	// The torque command: per unit of the bus for the voltage path.
	Loop& SetCommand(ValueType command) {
		state.command = command;
		return *this;
	}


	// One tick: the angle source, the torque path, then the modulator. The duties are clamped to [0, 1] at the end.
	Loop& Resolve() {
		if (!state.running) {
			state.duty[0] = ValueType(0.5);
			state.duty[1] = ValueType(0.5);
			state.duty[2] = ValueType(0.5);
			return *this;
		}

		if constexpr (Config::template Has<Tag::AbsoluteSensor>) {
			Tag::AbsoluteSensor::Step<ValueType>(settings, state);
		}
		if constexpr (Config::template Has<Tag::VoltageMode>) {
			Tag::VoltageMode::Step<ValueType>(settings, state);
		}
		if constexpr (Config::template Has<Tag::SinePwm>) {
			Tag::SinePwm::Step<ValueType, Config::template Has<Tag::FastTrig>>(state);
		}

		for (ValueType& duty : state.duty) {
			if (duty < ValueType(0)) {
				duty = ValueType(0);
			}
			if (duty > ValueType(1)) {
				duty = ValueType(1);
			}
		}
		return *this;
	}


	// The duty cycles of the last tick.
	Out Get() const {
		Out out;
		out.duty[0] = state.duty[0];
		out.duty[1] = state.duty[1];
		out.duty[2] = state.duty[2];
		return out;
	}


	// Runs the loop again after Stop. The duties are 0.5 until the next Resolve.
	Loop& Start() {
		state.running = true;
		return *this;
	}


	// Holds the duties at 0.5 until Start.
	Loop& Stop() {
		state.running = false;
		return *this;
	}


	// The inputs back to zero. The running state is kept.
	Loop& Reset() {
		state.mechanical = ValueType(0);
		state.command = ValueType(0);
		state.theta = ValueType(0);
		return *this;
	}
};


}
