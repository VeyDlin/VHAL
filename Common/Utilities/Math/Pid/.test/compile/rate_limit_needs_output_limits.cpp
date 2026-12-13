// expect: PID: OutputRateLimit needs OutputLimits
#include <Utilities/Math/Pid/Controller.h>

using Bad = Pid::Controller<+[] {
	return Pid::Builder<float>().Proportional(1.0f).OutputRateLimit(10.0f).FixedRate(1000);
}>;

Bad bad;
