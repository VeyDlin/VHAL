// expect: constraints not satisfied
#include <Utilities/Math/PID/Controller.h>

using Plain = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(1.0f).FixedRate(1000);
}>;

void Use(Plain& plain) {
	plain.SetFeedforward(0.5f);
}
