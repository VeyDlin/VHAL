// expect: PID: Velocity has no DerivativeOnMeasurement: remove it
#include <Utilities/Math/Pid/Controller.h>

using Bad = Pid::Controller<+[] {
	return Pid::Builder<float>().Proportional(1.0f).Derivative(0.1f).DerivativeOnMeasurement().Velocity().FixedRate(1000);
}>;

Bad bad;
