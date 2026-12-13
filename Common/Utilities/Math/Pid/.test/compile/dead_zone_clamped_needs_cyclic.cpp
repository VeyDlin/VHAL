// expect: PID: DeadZoneClamped needs CyclicInput(min, max)
#include <Utilities/Math/Pid/Controller.h>

using Bad = Pid::Controller<+[] {
	return Pid::Builder<float>().Proportional(1.0f).DeadZoneClamped(85.0f, 95.0f).VariableRate();
}>;

Bad bad;
