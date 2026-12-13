// expect: FOC: Mtpa needs Ld and Lq to differ
#include <Utilities/Math/FOC/Loop.h>


using PidController = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(1.0f).FixedRate(16384);
}>;

using Surface = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().AbsoluteSensor(4).CurrentSense().template CurrentLoop<PidController, PidController>().Mtpa(0.1, 0.02, 0.02).SinePwm();
}>;

Surface loop;
