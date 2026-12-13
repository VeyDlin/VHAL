// expect: FOC: Mtpa is not given with Alignment
#include <Utilities/Math/FOC/Loop.h>


using PidController = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(1.0f).FixedRate(16384);
}>;

using Aligned = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().AbsoluteSensor(4).Alignment(100, 0.1f).CurrentSense().template CurrentLoop<PidController, PidController>()
		.Mtpa(0.1, 0.02, 0.03).SinePwm();
}>;

Aligned loop;
