// expect: PID: Velocity has no CyclicInput: remove it
#include <Utilities/Math/Pid/Controller.h>

using Bad = Pid::Controller<+[] {
	return Pid::Builder<float>().Proportional(1.0f).CyclicInput(0.0f, 360.0f).Velocity().FixedRate(1000);
}>;

Bad bad;
