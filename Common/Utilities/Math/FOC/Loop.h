#pragma once
#include <Utilities/Math/FOC/LoopBuilder.h>
#include <Utilities/Math/FOC/LoopState.h>
#include <Utilities/Math/FOC/FOC.h>
#include <cmath>


// A field oriented loop whose modules are chosen by its configuration (FOC::LoopBuilder). Loop<Make> takes a function that
// returns the builder, as in
//   using Servo = FOC::Loop<+[] {
//   	return FOC::LoopBuilder<float>().AbsoluteSensor(4).VoltageMode().SinePwm();
//   }>;
// A module that is not in the builder has no code, no field, no step and no setter: the setters, the data and the steps come from the modules of
// the configuration, in the order of their roles and of ModuleList.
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
	static constexpr Config config = Make();
	LoopState<ValueType> state;


public:
	// Constant when every module's initial data is constant, so a loop of global scope needs no start-up code.
	constexpr Loop() {
		Config::InitData(*this, config);
	}


	// One tick: the steps of the configured modules, by role in the order of the roles, then the clamp of the duties to [0, 1].
	// A stopped loop, and a tick with a NaN or an infinite input (float and double) or a position count at its IQ limit, outputs the
	// zero vector: every duty is 0.5.
	Loop& Resolve() {
		// Every module's Finite is a constant true for an IQ, except the position count at its limit, so an IQ loop pays only for that.
		bool finite = Config::AllFinite(*this);
		if (!state.running || !finite) {
			state.duty[0] = ValueType(0.5);
			state.duty[1] = ValueType(0.5);
			state.duty[2] = ValueType(0.5);
			Config::HaltAll(*this);
			return *this;
		}

		auto step = [&]<typename Module>() {
			Module::Step(config, state, *this);
		};
		StepOrder<Config, ModuleList>::template Run<Role::angleSource>(step);
		StepOrder<Config, ModuleList>::template Run<Role::sensing>(step);
		StepOrder<Config, ModuleList>::template Run<Role::loops>(step);
		StepOrder<Config, ModuleList>::template Run<Role::torque>(step);
		StepOrder<Config, ModuleList>::template Run<Role::modulation>(step);
		StepOrder<Config, ModuleList>::template Run<Role::bus>(step);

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


	// Runs the loop again after Stop. The duties are 0.5 until the next Resolve, and the first tick after Start has no speed.
	Loop& Start() {
		state.running = true;
		Config::RestartAll(*this);
		return *this;
	}


	// Holds the duties at 0.5 until Start.
	Loop& Stop() {
		state.running = false;
		return *this;
	}


	// The run-time values of every module back to their reset values, and the signals of the tick to zero. The running state and
	// the build-time zero are kept.
	Loop& Reset() {
		Config::ResetAll(*this);
		state.theta = ValueType(0);
		state.vd = ValueType(0);
		state.vq = ValueType(0);
		return *this;
	}
};


}
