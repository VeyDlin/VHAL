// expect: PID: SetpointWeights needs Proportional
#include <Utilities/Math/Pid/Controller.h>

using Bad = Pid::Controller<+[] {
	return Pid::Builder<float>().Integral(1.0f).SetpointWeights(0.5f, 1.0f).FixedRate(1000);
}>;

Bad bad;
