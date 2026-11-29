// expect: FOC: FieldWeakening's coefficient is beyond the range of the number type
#include <Utilities/Math/FOC/Loop.h>


using Pid = PID::Controller<+[] {
	return PID::Builder<IQ<24, 64>>().Proportional(0.05f).Integral(52.0f).OutputLimits(-1.0f, 1.0f).FixedRate(16384);
}>;

// crossD = 2 pi fs Lq / Vbus = 0.0131, whose reciprocal 76 is beyond the square root of the IQ<24> range (11.3).
using Small = FOC::Loop<+[] {
	return FOC::LoopBuilder<IQ<24, 64>>().AbsoluteSensor(4).CurrentSense().template CurrentLoop<Pid, Pid>()
		.Decoupling(1e-5, 1e-5, 0.02, 5000.0, 24.0).FieldWeakening().SinePwm();
}>;

Small loop;
