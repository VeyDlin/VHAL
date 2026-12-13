// expect: FOC: Mtpa's current constant is beyond the range of the number type
#include <Utilities/Math/FOC/Loop.h>


using PidController = PID::Controller<+[] {
	return PID::Builder<IQ<24, 64>>().Proportional(0.05f).Integral(52.0f).OutputLimits(-1.0f, 1.0f).FixedRate(16384);
}>;

// c = psi / (2 (Lq - Ld)) = 10 / (2 * 0.02) = 250, beyond the 128 of IQ<24>.
using Big = FOC::Loop<+[] {
	return FOC::LoopBuilder<IQ<24, 64>>().AbsoluteSensor(4).CurrentSense().template CurrentLoop<PidController, PidController>()
		.Mtpa(10.0, 0.01, 0.03).SinePwm();
}>;

Big loop;
