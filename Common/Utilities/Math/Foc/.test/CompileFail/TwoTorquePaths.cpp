// expect: FOC: one torque path: VoltageMode or CurrentLoop
#include <Utilities/Math/Foc/Loop.h>


using PidController = Pid::Controller<+[] {
	return Pid::Builder<float>().Proportional(1.0f).FixedRate(16384);
}>;

using TwoPaths = Foc::Loop<+[] {
	return Foc::LoopBuilder<float>().AbsoluteSensor(4).CurrentSense().VoltageMode().template CurrentLoop<PidController, PidController>().SinePwm();
}>;

TwoPaths loop;
