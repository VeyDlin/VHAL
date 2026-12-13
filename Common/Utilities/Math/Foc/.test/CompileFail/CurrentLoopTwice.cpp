// expect: FOC: CurrentLoop is given twice
#include <Utilities/Math/Foc/Loop.h>


using PidController = Pid::Controller<+[] {
	return Pid::Builder<float>().Proportional(1.0f).FixedRate(16384);
}>;

using Other = Pid::Controller<+[] {
	return Pid::Builder<float>().Proportional(2.0f).FixedRate(16384);
}>;

using Twice = Foc::Loop<+[] {
	return Foc::LoopBuilder<float>().AbsoluteSensor(4).CurrentSense().template CurrentLoop<PidController, PidController>().template CurrentLoop<Other, Other>().SinePwm();
}>;

Twice loop;
