// expect: FOC: SpeedLoop needs CurrentLoop
#include <Utilities/Math/FOC/Loop.h>


using Pid = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(1.0f).FixedRate(4096);
}>;

using Voltage = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().AbsoluteSensor(4).VoltageMode().template SpeedLoop<Pid>(4).SinePwm();
}>;

Voltage loop;
