// expect: PID: OutputRateLimit needs OutputLimits
#include <Utilities/Math/PID/Controller.h>

using Bad = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(1.0f).OutputRateLimit(10.0f).FixedRate(1000);
}>;

Bad bad;
