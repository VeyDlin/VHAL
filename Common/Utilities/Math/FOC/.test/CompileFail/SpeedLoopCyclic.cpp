// expect: FOC: the speed controller is not cyclic
#include <Utilities/Math/FOC/Loop.h>


using Current = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(1.0f).FixedRate(16384);
}>;

using Speed = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(1.0f).CyclicInput(0.0f, 1.0f).FixedRate(4096);
}>;

using Drive = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().AbsoluteSensor(4).CurrentSense().template CurrentLoop<Current, Current>()
		.template SpeedLoop<Speed>(4).SinePwm();
}>;

Drive loop;
