// expect: FOC: SpeedLoop needs CurrentLoop
#include <Utilities/Math/Foc/Loop.h>


using PidController = Pid::Controller<+[] {
	return Pid::Builder<float>().Proportional(1.0f).FixedRate(4096);
}>;

using Voltage = Foc::Loop<+[] {
	return Foc::LoopBuilder<float>().AbsoluteSensor(4).VoltageMode().template SpeedLoop<PidController>(4).SinePwm();
}>;

Voltage loop;
