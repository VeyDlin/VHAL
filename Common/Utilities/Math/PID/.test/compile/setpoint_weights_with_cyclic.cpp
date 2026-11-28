// expect: PID: SetpointWeights is refused with CyclicInput
#include <Utilities/Math/PID/Controller.h>

using Bad = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(1.0f).SetpointWeights(0.5f, 1.0f).CyclicInput(0.0f, 360.0f).FixedRate(1000);
}>;

Bad bad;
