// expect: PID: FixedRate needs a rate above zero
#include <Utilities/Math/PID/Controller.h>

using Bad = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(1.0f).FixedRate(0);
}>;

Bad bad;
