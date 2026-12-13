// expect: PID: Proportional is given twice
#include <Utilities/Math/Pid/Controller.h>

using Bad = Pid::Controller<+[] {
	return Pid::Builder<float>().Proportional(1.0f).Proportional(2.0f).FixedRate(1000);
}>;

Bad bad;
