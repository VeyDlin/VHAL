// expect: constraints not satisfied
#include <Utilities/Math/Pid/Controller.h>

using Plain = Pid::Controller<+[] {
	return Pid::Builder<float>().Proportional(1.0f).FixedRate(1000);
}>;

void Use(Plain& plain) {
	plain.SetFeedforward(0.5f);
}
