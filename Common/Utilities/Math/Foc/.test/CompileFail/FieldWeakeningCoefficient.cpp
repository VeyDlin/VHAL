// expect: FOC: FieldWeakening's coefficient is beyond the range of the number type
#include <Utilities/Math/Foc/Loop.h>


using PidController = Pid::Controller<+[] {
	return Pid::Builder<IQ<24, 64>>().Proportional(0.05f).Integral(52.0f).OutputLimits(-1.0f, 1.0f).FixedRate(16384);
}>;

// crossD = 2 pi fs Lq / Vbus = 0.00654, whose reciprocal 153 is beyond the 128 of IQ<24>.
using Small = Foc::Loop<+[] {
	return Foc::LoopBuilder<IQ<24, 64>>().AbsoluteSensor(4).CurrentSense().template CurrentLoop<PidController, PidController>()
		.Decoupling(5e-6, 5e-6, 0.02, 5000.0, 24.0).FieldWeakening().SinePwm();
}>;

Small loop;
