// expect: PID: Velocity has no ConditionalIntegration: remove it
#include <Utilities/Math/PID/Controller.h>

using Bad = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(1.0f).Integral(1.0f).OutputLimits(-1.0f, 1.0f).ConditionalIntegration().Velocity().FixedRate(1000);
}>;

Bad bad;
