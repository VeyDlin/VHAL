// expect: PID: DerivativeFilter needs Derivative
#include <Utilities/Math/Pid/Controller.h>

using Bad = Pid::Controller<+[] {
	return Pid::Builder<float>().Proportional(1.0f).DerivativeFilter(40.0f).FixedRate(1000);
}>;

Bad bad;
