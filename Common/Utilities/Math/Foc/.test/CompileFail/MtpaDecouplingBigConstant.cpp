// expect: FOC: Mtpa's current constant is beyond the range of the number type
#include <Utilities/Math/Foc/Loop.h>


using PidController = Pid::Controller<+[] {
	return Pid::Builder<IQ<24, 64>>().Proportional(0.05f).Integral(52.0f).OutputLimits(-1.0f, 1.0f).FixedRate(16384);
}>;

// Lq - Ld = 0.1 mH: c = psi / (2 (Lq - Ld)) = 0.02 / 0.0002 = 100 A, so 2c = 200 is beyond the 128 of IQ<24>.
using Big = Foc::Loop<+[] {
	return Foc::LoopBuilder<IQ<24, 64>>().AbsoluteSensor(4).CurrentSense().template CurrentLoop<PidController, PidController>()
		.Decoupling(0.001, 0.0011, 0.02, 5000.0, 24.0).Mtpa().SinePwm();
}>;

Big loop;
