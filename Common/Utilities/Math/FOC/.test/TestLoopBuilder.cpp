#include "FOCCheck.h"
#include <Utilities/Math/FOC/Loop.h>
#include <Utilities/Math/PID/Controller.h>
#include <cmath>


// Host checks for the loop builder: the module set does not depend on the order of the calls, the settings are the
// ones given, the setters and the running state of the loop act as their wiki page says, and a configuration whose module
// set is valid compiles. The refused configurations are in .test/CompileFail, one snippet each.


namespace {

// The same three modules in two orders, with the zero offset given in the other builder's order too.
constexpr auto orderFirst = FOC::LoopBuilder<float>().AbsoluteSensor(4).Zero(0.1f).VoltageMode().SinePwm();
constexpr auto orderSecond = FOC::LoopBuilder<float>().SinePwm().VoltageMode().Zero(0.1f).AbsoluteSensor(4);

using FirstConfig = decltype(orderFirst);
using SecondConfig = decltype(orderSecond);


void OrderChecks() {
	using Sensor = FOC::Tag::AbsoluteSensor;
	using Zero = FOC::Tag::ZeroOffset;
	using Torque = FOC::Tag::VoltageMode;
	using Modulator = FOC::Tag::SinePwm;
	using Trig = FOC::Tag::LibraryTrig;

	bool sameSet = FirstConfig::Has<Sensor> == SecondConfig::Has<Sensor> && FirstConfig::Has<Zero> == SecondConfig::Has<Zero>
		&& FirstConfig::Has<Torque> == SecondConfig::Has<Torque> && FirstConfig::Has<Modulator> == SecondConfig::Has<Modulator>
		&& FirstConfig::Has<Trig> == SecondConfig::Has<Trig>;
	FOCCheck::Expect(sameSet, "builder order: the same module set for any order", __LINE__);
	FOCCheck::Expect(FirstConfig::Has<Sensor> && FirstConfig::Has<Torque> && FirstConfig::Has<Modulator>,
		"builder order: the chosen modules are held", __LINE__);
	FOCCheck::Expect(!FirstConfig::Has<Trig>, "builder order: LibraryTrig is absent when not chosen", __LINE__);
	using PoleConfig = FOC::Tag::AbsoluteSensor::Config<float>;
	using ZeroConfig = FOC::Tag::ZeroOffset::Config<float>;
	FOCCheck::Expect(static_cast<const PoleConfig&>(orderFirst).polePairs == 4 && static_cast<const PoleConfig&>(orderSecond).polePairs == 4,
		"builder order: the pole pairs are kept in both orders", __LINE__);
	FOCCheck::Expect(std::fabs(static_cast<const ZeroConfig&>(orderFirst).value - 0.1f) < 1e-6f
		&& std::fabs(static_cast<const ZeroConfig&>(orderSecond).value - 0.1f) < 1e-6f,
		"builder order: the zero offset is kept in both orders", __LINE__);
}


// Two modules of one role, each with a step that records its visit. The builder holds them in the reverse of the list, and the
// steps still run in the order of the list: the order of the calls never matters within a role.
struct FirstSensor : FOC::ModuleTag<FOC::Role::sensing, FirstSensor> {
};


struct SecondSensor : FOC::ModuleTag<FOC::Role::sensing, SecondSensor> {
};


// The step of the sensing test: it notes which module visited it, 1 for FirstSensor and 2 for SecondSensor, in the order of the visits.
struct SensingVisits {
	int visits[2] = {0, 0};
	int count = 0;


	template<typename Module>
	void operator()() {
		visits[count] = std::is_same_v<Module, FirstSensor> ? 1 : 2;
		count++;
	}
};


void StepOrderChecks() {
	using Chain = FOC::LoopBuilder<float, SecondSensor, FirstSensor>;
	using Order = TypeList::List<FirstSensor, SecondSensor>;
	SensingVisits record;

	FOC::StepOrder<Chain, Order>::template Run<FOC::Role::sensing>(record);

	FOCCheck::Expect(record.count == 2 && record.visits[0] == 1 && record.visits[1] == 2,
		"steps of one role run in the list order, not the call order", __LINE__);
}


// A loop with one module of each role that has a step: a tick visits them in the order of the roles, the currents first (CurrentSense
// reads no angle, so it runs before the angle source), then the angle source, sensing, the loops, the torque path, the modulation and
// the bus. The angle join has no module yet, so it has no step in the chain.
using RoleLoop = FOC::Loop<+[] {
	using PidController = PID::Controller<+[] {
		return PID::Builder<float>().Proportional(0.2f).FixedRate(1000);
	}>;
	using Current = PID::Controller<+[] {
		return PID::Builder<float>().Proportional(0.5f).FixedRate(1000);
	}>;
	return FOC::LoopBuilder<float>().AbsoluteSensor(4).Alignment(3, 0.2f).CurrentSense().CurrentLoop<Current, Current>()
		.SpeedLoop<PidController>(4).SpaceVector().BusCompensation(24.0f);
}>;


// The step of the tick test: it notes the role of each visited module, in the order of the visits.
struct RoleLog {
	static constexpr int capacity = 7;

	FOC::Role visited[capacity] = {};
	int count = 0;


	template<typename Module>
	void operator()() {
		if (count < capacity) {
			visited[count] = Module::role;
		}
		count++;
	}
};


void RoleOrderTickChecks() {
	const FOC::Role expected[RoleLog::capacity] = {
		FOC::Role::currents,
		FOC::Role::angleSource,
		FOC::Role::sensing,
		FOC::Role::loops,
		FOC::Role::torque,
		FOC::Role::modulation,
		FOC::Role::bus
	};
	RoleLog log;
	FOC::StepOrder<RoleLoop::Config, FOC::ModuleList>::Tick(log);

	bool sameOrder = log.count == RoleLog::capacity;
	for (int k = 0; sameOrder && k < RoleLog::capacity; k++) {
		sameOrder = log.visited[k] == expected[k];
	}
	FOCCheck::Expect(sameOrder, "tick order: currents, angle source, sensing, loops, torque, modulation, bus", __LINE__);
}


// A float loop with the sine and cosine of Math/Trig.h (the default), and a float loop with the LibraryTrig option.
using TrigLoop = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().AbsoluteSensor(4).VoltageMode().SinePwm();
}>;

using LibraryLoop = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().AbsoluteSensor(4).LibraryTrig().VoltageMode().SinePwm();
}>;


// The start and stop state: while stopped the duties are 0.5, and Start resumes the loop.
void RunningChecks() {
	using Smallest = FOC::Loop<+[] {
		return FOC::LoopBuilder<float>().AbsoluteSensor(4).VoltageMode().SinePwm();
	}>;

	// At electrical angle 0 with command 0.25: duty b = 0.5 + sqrt3/2 * 0.25.
	const float dutyB = 0.5f + 0.8660254f * 0.25f;

	Smallest loop;
	loop.SetMechanicalAngle(0.0f).SetCommand(0.25f).Resolve();
	FOCCheck::Expect(std::fabs(loop.Get().duty[1] - dutyB) < 1e-6f, "loop running: duty b at angle 0 is 0.5 + sqrt3/2 * command", __LINE__);

	loop.Stop().SetCommand(0.25f).Resolve();
	FOCCheck::Expect(loop.Get().duty[1] == 0.5f && loop.Get().duty[2] == 0.5f, "loop stopped: duties are 0.5", __LINE__);

	loop.Start().Resolve();
	FOCCheck::Expect(std::fabs(loop.Get().duty[1] - dutyB) < 1e-6f, "loop started again: duty b is back", __LINE__);
}


// Reset calls each configured module's reset: the shaft angle and the command go to zero, so the duties are those of angle 0 and
// command 0, which are 0.5 exactly (each module's reset is its own static function).
void ResetChecks() {
	using Smallest = FOC::Loop<+[] {
		return FOC::LoopBuilder<float>().AbsoluteSensor(4).VoltageMode().SinePwm();
	}>;

	Smallest loop;
	loop.SetMechanicalAngle(0.3f).SetCommand(0.25f).Resolve();
	loop.Reset().Resolve();
	FOC::LoopOut<float> out = loop.Get();
	FOCCheck::Expect(out.duty[0] == 0.5f && out.duty[1] == 0.5f && out.duty[2] == 0.5f, "Reset: the module values go to zero", __LINE__);
}


// Each duty of a float loop is in [0, 1] for a command in the linear range, with either sine and cosine.
template<typename Loop>
void DutyRangeChecks(const char* label) {
	Loop loop;
	bool inRange = true;

	for (int k = 0; k < 360; k++) {
		loop.SetMechanicalAngle(static_cast<float>(k) / 360.0f).SetCommand(0.5f).Resolve();
		FOC::LoopOut<float> out = loop.Get();
		for (float duty : out.duty) {
			inRange = inRange && duty >= 0.0f && duty <= 1.0f;
		}
	}

	FOCCheck::Expect(inRange, label, __LINE__);
}

}


int main() {
	OrderChecks();
	StepOrderChecks();
	RoleOrderTickChecks();
	RunningChecks();
	DutyRangeChecks<TrigLoop>("float loop: duties in [0, 1] at command 0.5, Math/Trig.h");
	DutyRangeChecks<LibraryLoop>("float loop: duties in [0, 1] at command 0.5, LibraryTrig");
	ResetChecks();
	return FOCCheck::Finish();
}
