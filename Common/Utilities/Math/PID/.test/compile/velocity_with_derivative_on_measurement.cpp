// expect: PID: Velocity has no DerivativeOnMeasurement: remove it
#include <Utilities/Math/PID/Controller.h>

using Bad = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(1.0f).Derivative(0.1f).DerivativeOnMeasurement().Velocity().FixedRate(1000);
}>;

Bad bad;
