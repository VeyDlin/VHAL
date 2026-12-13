// expect: FOC: one speed module: SpeedLoop or SpeedScale
#include <Utilities/Math/Foc/Loop.h>


using PidController = Pid::Controller<+[] {
	return Pid::Builder<float>().Proportional(1.0f).FixedRate(4096);
}>;

using Current = Pid::Controller<+[] {
	return Pid::Builder<float>().Proportional(1.0f).FixedRate(16384);
}>;

using Drive = Foc::Loop<+[] {
	return Foc::LoopBuilder<float>().AbsoluteSensor(4).CurrentSense().template CurrentLoop<Current, Current>()
		.template SpeedLoop<PidController>(4).template SpeedScale<PidController>(4).SinePwm();
}>;

Drive loop;
