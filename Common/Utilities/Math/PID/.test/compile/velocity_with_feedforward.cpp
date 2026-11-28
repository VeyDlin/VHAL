// expect: PID: Velocity has no Feedforward: remove it
#include <Utilities/Math/PID/Controller.h>

using Bad = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(1.0f).Feedforward().Velocity().FixedRate(1000);
}>;

Bad bad;
