// expect: PID: Velocity has no ConditionalIntegration: remove it
#include <Utilities/Math/Pid/Controller.h>

using Bad = Pid::Controller<+[] {
	return Pid::Builder<float>().Proportional(1.0f).Integral(1.0f).OutputLimits(-1.0f, 1.0f).ConditionalIntegration().Velocity().FixedRate(1000);
}>;

Bad bad;
