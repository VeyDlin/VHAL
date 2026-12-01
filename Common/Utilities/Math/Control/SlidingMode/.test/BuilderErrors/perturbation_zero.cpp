// expect: SuperTwisting: Perturbation needs a positive bound L
#include <Utilities/Math/Control/SlidingMode/SuperTwisting.h>


// A zero bound gives zero gains, which the condition of Moreno and Osorio cannot hold for.
using Rejected = Control::SuperTwisting<+[] {
	return Control::SuperTwistingBuilder<float>()
		.Perturbation(0.0f)
		.FixedRate(1000);
}>;

int main() {
	return static_cast<int>(sizeof(Rejected) == 0);
}
