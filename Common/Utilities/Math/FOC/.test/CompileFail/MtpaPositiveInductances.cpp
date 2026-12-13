// expect: FOC: Mtpa needs positive inductances
#include <Utilities/Math/FOC/Loop.h>


using PidController = PID::Controller<+[] {
	return PID::Builder<IQ<24, 64>>().Proportional(0.05f).Integral(52.0f).OutputLimits(-1.0f, 1.0f).FixedRate(16384);
}>;

// A negative Lq is not an inductance.
using Negative = FOC::Loop<+[] {
	return FOC::LoopBuilder<IQ<24, 64>>().AbsoluteSensor(4).CurrentSense().template CurrentLoop<PidController, PidController>()
		.Mtpa(0.1, 0.02, -0.03).SinePwm();
}>;

Negative loop;
