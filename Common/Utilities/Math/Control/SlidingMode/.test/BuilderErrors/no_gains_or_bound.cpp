// expect: SuperTwisting: choose the gains with Gains(k1, k2) or the bound with Perturbation(L)
#include <Utilities/Math/Control/SlidingMode/SuperTwisting.h>


// No gains and no bound: the block would have no law.
using Rejected = Control::SuperTwisting<+[] {
	return Control::SuperTwistingBuilder<float>()
		.OutputRateLimit(100.0f)
		.FixedRate(1000);
}>;

int main() {
	return static_cast<int>(sizeof(Rejected) == 0);
}
