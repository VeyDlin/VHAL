// expect: PID: Velocity has no SetpointWeights: remove it
#include <Utilities/Math/Pid/Controller.h>

using Bad = Pid::Controller<+[] {
	return Pid::Builder<float>().Proportional(1.0f).SetpointWeights(0.5f, 1.0f).Velocity().FixedRate(1000);
}>;

Bad bad;
