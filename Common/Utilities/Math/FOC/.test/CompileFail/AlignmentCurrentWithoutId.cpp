// expect: FOC: Alignment in current mode needs the id current
#include <Utilities/Math/FOC/Loop.h>


using Current = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(1.0f).FixedRate(16384);
}>;

using Drive = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().AbsoluteSensor(4).Alignment(100).CurrentSense().template CurrentLoop<Current, Current>().SinePwm();
}>;

Drive loop;
