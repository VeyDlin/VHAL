// expect: FOC: Alignment in current mode needs the id current
#include <Utilities/Math/Foc/Loop.h>


using Current = Pid::Controller<+[] {
	return Pid::Builder<float>().Proportional(1.0f).FixedRate(16384);
}>;

using Drive = Foc::Loop<+[] {
	return Foc::LoopBuilder<float>().AbsoluteSensor(4).Alignment(100).CurrentSense().template CurrentLoop<Current, Current>().SinePwm();
}>;

Drive loop;
