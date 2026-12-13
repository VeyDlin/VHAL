// expect: FOC: Mtpa takes its constants from Decoupling
#include <Utilities/Math/Foc/Loop.h>


using PidController = Pid::Controller<+[] {
	return Pid::Builder<IQ<24, 64>>().Proportional(0.05f).Integral(52.0f).OutputLimits(-1.0f, 1.0f).FixedRate(16384);
}>;

// The Decoupling option gives the constants of the same motor; Mtpa(psi, Ld, Lq) would give a second copy.
using Both = Foc::Loop<+[] {
	return Foc::LoopBuilder<IQ<24, 64>>().AbsoluteSensor(4).CurrentSense().template CurrentLoop<PidController, PidController>()
		.Decoupling(0.02, 0.03, 0.02, 5000.0, 24.0).Mtpa(0.02, 0.02, 0.03).SinePwm();
}>;

Both loop;
