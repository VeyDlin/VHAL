// expect: PID: ConditionalIntegration needs OutputLimits
#include <Utilities/Math/Pid/Controller.h>

using Bad = Pid::Controller<+[] {
	return Pid::Builder<float>().Integral(1.0f).ConditionalIntegration().FixedRate(1000);
}>;

Bad bad;
