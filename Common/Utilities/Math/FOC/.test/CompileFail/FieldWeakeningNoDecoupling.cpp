// expect: FOC: FieldWeakening needs Decoupling
#include <Utilities/Math/FOC/Loop.h>


using Pid = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(1.0f).FixedRate(16384);
}>;

using NoConstants = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().AbsoluteSensor(4).CurrentSense().template CurrentLoop<Pid, Pid>().FieldWeakening().SinePwm();
}>;

NoConstants loop;
