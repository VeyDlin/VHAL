// expect: PID: SetpointWeights needs Proportional
#include <Utilities/Math/PID/Controller.h>

using Bad = PID::Controller<+[] {
	return PID::Builder<float>().Integral(1.0f).SetpointWeights(0.5f, 1.0f).FixedRate(1000);
}>;

Bad bad;
