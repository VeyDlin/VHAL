// expect: FOC: Mtpa needs Ld and Lq to differ
#include <Utilities/Math/Foc/Loop.h>


using PidController = Pid::Controller<+[] {
	return Pid::Builder<float>().Proportional(1.0f).FixedRate(16384);
}>;

using Surface = Foc::Loop<+[] {
	return Foc::LoopBuilder<float>().AbsoluteSensor(4).CurrentSense().template CurrentLoop<PidController, PidController>().Mtpa(0.1, 0.02, 0.02).SinePwm();
}>;

Surface loop;
