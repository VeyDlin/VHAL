// expect: PID: Velocity has no Feedforward: remove it
#include <Utilities/Math/Pid/Controller.h>

using Bad = Pid::Controller<+[] {
	return Pid::Builder<float>().Proportional(1.0f).Feedforward().Velocity().FixedRate(1000);
}>;

Bad bad;
