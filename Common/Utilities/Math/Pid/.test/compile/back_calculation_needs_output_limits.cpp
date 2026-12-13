// expect: PID: BackCalculation needs OutputLimits
#include <Utilities/Math/Pid/Controller.h>

using Bad = Pid::Controller<+[] {
	return Pid::Builder<float>().Proportional(1.0f).Integral(1.0f).BackCalculation(0.5f).FixedRate(1000);
}>;

Bad bad;
