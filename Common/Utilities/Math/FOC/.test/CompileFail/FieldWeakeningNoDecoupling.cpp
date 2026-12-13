// expect: FOC: FieldWeakening needs Decoupling
#include <Utilities/Math/FOC/Loop.h>


using PidController = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(1.0f).FixedRate(16384);
}>;

using NoConstants = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().AbsoluteSensor(4).CurrentSense().template CurrentLoop<PidController, PidController>().FieldWeakening().SinePwm();
}>;

NoConstants loop;
