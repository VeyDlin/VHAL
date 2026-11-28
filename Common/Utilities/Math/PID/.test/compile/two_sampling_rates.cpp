// expect: PID: choose one sampling rate
#include <Utilities/Math/PID/Controller.h>

using Bad = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(1.0f).FixedRate(1000).VariableRate();
}>;

Bad bad;
