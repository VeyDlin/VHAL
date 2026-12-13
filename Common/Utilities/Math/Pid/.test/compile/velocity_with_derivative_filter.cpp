// expect: PID: Velocity has no DerivativeFilter: remove it
#include <Utilities/Math/Pid/Controller.h>

using Bad = Pid::Controller<+[] {
	return Pid::Builder<float>().Proportional(1.0f).Derivative(0.1f).DerivativeFilter(20.0f).Velocity().FixedRate(1000);
}>;

Bad bad;
