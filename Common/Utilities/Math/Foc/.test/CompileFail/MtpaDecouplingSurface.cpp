// expect: FOC: Mtpa needs Ld and Lq to differ
#include <Utilities/Math/Foc/Loop.h>


using PidController = Pid::Controller<+[] {
	return Pid::Builder<IQ<24, 64>>().Proportional(0.05f).Integral(52.0f).OutputLimits(-1.0f, 1.0f).FixedRate(16384);
}>;

// Ld = Lq: the decoupling coefficients crossD and crossQd are equal, so c = crossPsi / (2 (crossD - crossQd)) has no value.
using Surface = Foc::Loop<+[] {
	return Foc::LoopBuilder<IQ<24, 64>>().AbsoluteSensor(4).CurrentSense().template CurrentLoop<PidController, PidController>()
		.Decoupling(0.02, 0.02, 0.02, 5000.0, 24.0).Mtpa().SinePwm();
}>;

Surface loop;
