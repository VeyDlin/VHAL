// expect: PID: FixedRate needs a rate above zero
#include <Utilities/Math/Pid/Controller.h>

using Bad = Pid::Controller<+[] {
	return Pid::Builder<float>().Proportional(1.0f).FixedRate(0);
}>;

Bad bad;
