// expect: FOC: the speed controller is not cyclic
#include <Utilities/Math/Foc/Loop.h>


using Current = Pid::Controller<+[] {
	return Pid::Builder<float>().Proportional(1.0f).FixedRate(16384);
}>;

using Speed = Pid::Controller<+[] {
	return Pid::Builder<float>().Proportional(1.0f).CyclicInput(0.0f, 1.0f).FixedRate(4096);
}>;

using Drive = Foc::Loop<+[] {
	return Foc::LoopBuilder<float>().AbsoluteSensor(4).CurrentSense().template CurrentLoop<Current, Current>()
		.template SpeedLoop<Speed>(4).SinePwm();
}>;

Drive loop;
