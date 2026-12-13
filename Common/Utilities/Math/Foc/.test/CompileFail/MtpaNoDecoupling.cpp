// expect: FOC: Mtpa with no arguments needs Decoupling
#include <Utilities/Math/Foc/Loop.h>


using PidController = Pid::Controller<+[] {
	return Pid::Builder<IQ<24, 64>>().Proportional(0.05f).Integral(52.0f).OutputLimits(-1.0f, 1.0f).FixedRate(16384);
}>;

// Without Decoupling, Mtpa needs its three constants: Mtpa(psi, Ld, Lq).
using Bare = Foc::Loop<+[] {
	return Foc::LoopBuilder<IQ<24, 64>>().AbsoluteSensor(4).CurrentSense().template CurrentLoop<PidController, PidController>().Mtpa().SinePwm();
}>;

Bare loop;
