// expect: FOC: one speed module: SpeedLoop or SpeedScale
#include <Utilities/Math/FOC/Loop.h>


using Pid = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(1.0f).FixedRate(4096);
}>;

using Current = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(1.0f).FixedRate(16384);
}>;

using Drive = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().AbsoluteSensor(4).CurrentSense().template CurrentLoop<Current, Current>()
		.template SpeedLoop<Pid>(4).template SpeedScale<Pid>(4).SinePwm();
}>;

Drive loop;
