// expect: SuperTwisting: choose the tick rate with FixedRate(hz)
#include <Utilities/Math/Control/SlidingMode/SuperTwisting.h>


// Without a tick rate there is no period h, and the integrator has no step.
using Rejected = Control::SuperTwisting<+[] {
	return Control::SuperTwistingBuilder<float>()
		.Gains(1.0f, 0.5f);
}>;

int main() {
	return static_cast<int>(sizeof(Rejected) == 0);
}
