// expect: PID: IntegratorLimits needs Integral
#include <Utilities/Math/Pid/Controller.h>

using Bad = Pid::Controller<+[] {
	return Pid::Builder<float>().Proportional(1.0f).IntegratorLimits(-1.0f, 1.0f).FixedRate(1000);
}>;

Bad bad;
