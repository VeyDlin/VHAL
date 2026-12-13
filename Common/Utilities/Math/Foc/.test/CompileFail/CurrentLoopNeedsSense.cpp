// expect: FOC: CurrentLoop needs CurrentSense
#include <Utilities/Math/Foc/Loop.h>


using PidController = Pid::Controller<+[] {
	return Pid::Builder<float>().Proportional(1.0f).FixedRate(16384);
}>;

using NoSense = Foc::Loop<+[] {
	return Foc::LoopBuilder<float>().AbsoluteSensor(4).template CurrentLoop<PidController, PidController>().SinePwm();
}>;

NoSense loop;
