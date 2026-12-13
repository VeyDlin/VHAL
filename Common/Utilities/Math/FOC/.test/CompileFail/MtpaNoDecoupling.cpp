// expect: FOC: Mtpa with no arguments needs Decoupling
#include <Utilities/Math/FOC/Loop.h>


using PidController = PID::Controller<+[] {
	return PID::Builder<IQ<24, 64>>().Proportional(0.05f).Integral(52.0f).OutputLimits(-1.0f, 1.0f).FixedRate(16384);
}>;

// Without Decoupling, Mtpa needs its three constants: Mtpa(psi, Ld, Lq).
using Bare = FOC::Loop<+[] {
	return FOC::LoopBuilder<IQ<24, 64>>().AbsoluteSensor(4).CurrentSense().template CurrentLoop<PidController, PidController>().Mtpa().SinePwm();
}>;

Bare loop;
