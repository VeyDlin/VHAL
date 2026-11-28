// expect: PID: DeadZone needs CyclicInput(min, max)
#include <Utilities/Math/PID/Controller.h>

using Bad = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(1.0f).DeadZone(85.0f, 95.0f).VariableRate();
}>;

Bad bad;
