// expect: FOC: CurrentLoop needs CurrentSense
#include <Utilities/Math/FOC/Loop.h>


using PidController = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(1.0f).FixedRate(16384);
}>;

using NoSense = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().AbsoluteSensor(4).template CurrentLoop<PidController, PidController>().SinePwm();
}>;

NoSense loop;
