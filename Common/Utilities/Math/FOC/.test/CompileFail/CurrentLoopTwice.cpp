// expect: FOC: CurrentLoop is given twice
#include <Utilities/Math/FOC/Loop.h>


using PidController = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(1.0f).FixedRate(16384);
}>;

using Other = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(2.0f).FixedRate(16384);
}>;

using Twice = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().AbsoluteSensor(4).CurrentSense().template CurrentLoop<PidController, PidController>().template CurrentLoop<Other, Other>().SinePwm();
}>;

Twice loop;
