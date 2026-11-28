#include "FOCCheck.h"
#include <Utilities/Math/FOC/Loop.h>
#include <cmath>


// Host checks for the loop builder: the module set does not depend on the order of the calls (rule C2), the settings are the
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
	using Trig = FOC::Tag::FastTrig;

	bool sameSet = FirstConfig::Has<Sensor> == SecondConfig::Has<Sensor> && FirstConfig::Has<Zero> == SecondConfig::Has<Zero>
		&& FirstConfig::Has<Torque> == SecondConfig::Has<Torque> && FirstConfig::Has<Modulator> == SecondConfig::Has<Modulator>
		&& FirstConfig::Has<Trig> == SecondConfig::Has<Trig>;
	FOCCheck::Expect(sameSet, "builder order: the same module set for any order", __LINE__);
	FOCCheck::Expect(FirstConfig::Has<Sensor> && FirstConfig::Has<Torque> && FirstConfig::Has<Modulator>,
		"builder order: the chosen modules are held", __LINE__);
	FOCCheck::Expect(!FirstConfig::Has<Trig>, "builder order: FastTrig is absent when not chosen", __LINE__);
	FOCCheck::Expect(orderFirst.settings.polePairs == 4 && orderSecond.settings.polePairs == 4,
		"builder order: the pole pairs are kept in both orders", __LINE__);
	FOCCheck::Expect(std::fabs(orderFirst.settings.zeroOffset - 0.1f) < 1e-6f && std::fabs(orderSecond.settings.zeroOffset - 0.1f) < 1e-6f,
		"builder order: the zero offset is kept in both orders", __LINE__);
}


// A loop with the fast trigonometry option. The option is a module like the others, so it has its own tag.
using FastLoop = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().AbsoluteSensor(4).FastTrig().VoltageMode().SinePwm();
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


// Each duty of the fast loop is in [0, 1] for the largest command of the linear range.
void FastTrigChecks() {
	FastLoop loop;
	bool inRange = true;

	for (int k = 0; k < 360; k++) {
		loop.SetMechanicalAngle(static_cast<float>(k) / 360.0f).SetCommand(0.5f).Resolve();
		FOC::LoopOut<float> out = loop.Get();
		for (float duty : out.duty) {
			inRange = inRange && duty >= 0.0f && duty <= 1.0f;
		}
	}

	FOCCheck::Expect(inRange, "FastTrig loop: duties in [0, 1] at command 0.5", __LINE__);
}

}


int main() {
	OrderChecks();
	RunningChecks();
	FastTrigChecks();
	return FOCCheck::Finish();
}
