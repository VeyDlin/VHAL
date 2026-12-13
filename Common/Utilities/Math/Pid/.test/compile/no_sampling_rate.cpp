// expect: PID: choose one sampling rate
#include <Utilities/Math/Pid/Controller.h>

using Bad = Pid::Controller<+[] {
	return Pid::Builder<float>().Proportional(1.0f);
}>;

Bad bad;
