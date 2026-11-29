#pragma once
#include <Utilities/Math/FOC/LoopBuilder.h>
#include <Utilities/Math/FOC/LoopState.h>
#include <Utilities/Math/FOC/FOC.h>
#include <cmath>


// A field oriented loop whose modules are chosen by its configuration (FOC::LoopBuilder). Loop<Make> takes a function that
// returns the builder: Loop<+[] { return FOC::LoopBuilder<float>().AbsoluteSensor(4).VoltageMode().SinePwm(); }>. A module that
// is not in the builder has no code, no field, no step and no setter: the setters and the data come from the modules of the
// configuration, and the state of the tick is reached only through LoopAccess.
//
// This file names no module. The builder methods come from FOC.h, and the steps, setters and data from the tags of the configuration.
namespace FOC {


template<auto (*Make)()>
class Loop : public RuntimeBases<Loop<Make>, decltype(Make())>, protected DataBases<decltype(Make())> {
	friend struct LoopAccess;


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
	// Constant when every module's initial data is constant, so a loop of global scope needs no start-up code.
	constexpr Loop() {
		Config::InitData(*this, settings);
	}


	// The torque command: per unit of the bus for the voltage path.
	Loop& SetCommand(ValueType command) {
		state.command = command;
		return *this;
	}


	// One tick: the steps of the configured modules in the order of their roles, then the clamp of the duties to [0, 1].
	Loop& Resolve() {
		// A stopped loop, and a tick with a NaN or an infinite angle or command, outputs the zero vector: every duty is 0.5. The
		// next finite tick resumes. IQ has no NaN or infinity, so the check is compiled out for it.
		bool finite = true;
		if constexpr (!IQType<ValueType>) {
			finite = std::isfinite(state.mechanical) && std::isfinite(state.command);
		}
		if (!state.running || !finite) {
			state.duty[0] = ValueType(0.5);
			state.duty[1] = ValueType(0.5);
			state.duty[2] = ValueType(0.5);
			return *this;
		}

		Config::RunTick(*this, settings, state);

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


	// The inputs back to zero. The running state and the zero offset are kept.
	Loop& Reset() {
		state.mechanical = ValueType(0);
		state.command = ValueType(0);
		state.theta = ValueType(0);
		return *this;
	}
};


}
