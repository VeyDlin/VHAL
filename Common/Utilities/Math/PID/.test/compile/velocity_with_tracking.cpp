// expect: PID: Velocity has no Tracking
#include <Utilities/Math/PID/Controller.h>

using Bad = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(1.0f).Tracking().Velocity().FixedRate(1000);
}>;

Bad bad;
