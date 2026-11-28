// expect: PID: IntegratorLimits needs Integral
#include <Utilities/Math/PID/Controller.h>

using Bad = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(1.0f).IntegratorLimits(-1.0f, 1.0f).FixedRate(1000);
}>;

Bad bad;
