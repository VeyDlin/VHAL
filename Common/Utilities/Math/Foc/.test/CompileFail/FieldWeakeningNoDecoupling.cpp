// expect: FOC: FieldWeakening needs Decoupling
#include <Utilities/Math/Foc/Loop.h>


using PidController = Pid::Controller<+[] {
	return Pid::Builder<float>().Proportional(1.0f).FixedRate(16384);
}>;

using NoConstants = Foc::Loop<+[] {
	return Foc::LoopBuilder<float>().AbsoluteSensor(4).CurrentSense().template CurrentLoop<PidController, PidController>().FieldWeakening().SinePwm();
}>;

NoConstants loop;
