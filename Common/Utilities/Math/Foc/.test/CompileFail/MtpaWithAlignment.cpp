// expect: FOC: Mtpa is not given with Alignment
#include <Utilities/Math/Foc/Loop.h>


using PidController = Pid::Controller<+[] {
	return Pid::Builder<float>().Proportional(1.0f).FixedRate(16384);
}>;

using Aligned = Foc::Loop<+[] {
	return Foc::LoopBuilder<float>().AbsoluteSensor(4).Alignment(100, 0.1f).CurrentSense().template CurrentLoop<PidController, PidController>()
		.Mtpa(0.1, 0.02, 0.03).SinePwm();
}>;

Aligned loop;
