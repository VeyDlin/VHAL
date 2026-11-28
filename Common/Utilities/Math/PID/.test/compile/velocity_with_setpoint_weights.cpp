// expect: PID: Velocity has no SetpointWeights: remove it
#include <Utilities/Math/PID/Controller.h>

using Bad = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(1.0f).SetpointWeights(0.5f, 1.0f).Velocity().FixedRate(1000);
}>;

Bad bad;
