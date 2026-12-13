// expect: constraints not satisfied
#include <Utilities/Math/Pid/Controller.h>

using Fixed = Pid::Controller<+[] {
	return Pid::Builder<float>().Proportional(1.0f).FixedRate(1000);
}>;

void Use(Fixed& fixed) {
	fixed.SetSamplingFrequency(500);
}
