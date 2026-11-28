// expect: PID: ConditionalIntegration needs OutputLimits
#include <Utilities/Math/PID/Controller.h>

using Bad = PID::Controller<+[] {
	return PID::Builder<float>().Integral(1.0f).ConditionalIntegration().FixedRate(1000);
}>;

Bad bad;
