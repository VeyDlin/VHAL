// expect: FOC: one torque path: VoltageMode or CurrentLoop
#include <Utilities/Math/FOC/Loop.h>


using PidController = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(1.0f).FixedRate(16384);
}>;

using TwoPaths = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().AbsoluteSensor(4).CurrentSense().VoltageMode().template CurrentLoop<PidController, PidController>().SinePwm();
}>;

TwoPaths loop;
