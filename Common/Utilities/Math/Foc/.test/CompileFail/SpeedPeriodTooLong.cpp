// expect: FOC: a speed period is beyond the range of the number type
#include <Utilities/Math/Foc/Loop.h>


using Current = Pid::Controller<+[] {
	return Pid::Builder<IQ<24, 64>>().Proportional(0.5f).FixedRate(16384);
}>;

using Speed = Pid::Controller<+[] {
	return Pid::Builder<IQ<24, 64>>().Proportional(0.5f).FixedRate(4096);
}>;

using Drive = Foc::Loop<+[] {
	return Foc::LoopBuilder<IQ<24, 64>>().AbsoluteSensor(4).CurrentSense().template CurrentLoop<Current, Current>()
		.template SpeedLoop<Speed>(400).SinePwm();
}>;

Drive loop;
