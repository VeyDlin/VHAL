// expect: constraints not satisfied
#include <Utilities/Math/PID/Controller.h>

using Fixed = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(1.0f).FixedRate(1000);
}>;

void Use(Fixed& fixed) {
	fixed.SetSamplingFrequency(500);
}
