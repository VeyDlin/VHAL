// expect: PID: Velocity has no Tracking
#include <Utilities/Math/Pid/Controller.h>

using Bad = Pid::Controller<+[] {
	return Pid::Builder<float>().Proportional(1.0f).Tracking().Velocity().FixedRate(1000);
}>;

Bad bad;
