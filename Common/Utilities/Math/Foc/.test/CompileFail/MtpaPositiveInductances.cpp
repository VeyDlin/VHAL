// expect: FOC: Mtpa needs positive inductances
#include <Utilities/Math/Foc/Loop.h>


using PidController = Pid::Controller<+[] {
	return Pid::Builder<IQ<24, 64>>().Proportional(0.05f).Integral(52.0f).OutputLimits(-1.0f, 1.0f).FixedRate(16384);
}>;

// A negative Lq is not an inductance.
using Negative = Foc::Loop<+[] {
	return Foc::LoopBuilder<IQ<24, 64>>().AbsoluteSensor(4).CurrentSense().template CurrentLoop<PidController, PidController>()
		.Mtpa(0.1, 0.02, -0.03).SinePwm();
}>;

Negative loop;
