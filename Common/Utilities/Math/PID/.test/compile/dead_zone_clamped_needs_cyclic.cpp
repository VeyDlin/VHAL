// expect: PID: DeadZoneClamped needs CyclicInput(min, max)
#include <Utilities/Math/PID/Controller.h>

using Bad = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(1.0f).DeadZoneClamped(85.0f, 95.0f).VariableRate();
}>;

Bad bad;
