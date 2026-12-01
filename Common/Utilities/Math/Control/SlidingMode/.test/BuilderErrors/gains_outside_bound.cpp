// expect: SuperTwisting: the gains fail the Moreno and Osorio condition for Perturbation(L)
#include <Utilities/Math/Control/SlidingMode/SuperTwisting.h>


// For L = 4 and k1 = 4 the sign gain must exceed 3 L + 2 L^2 / k1^2 = 14. The gain 13.86 is just below that boundary.
using Rejected = Control::SuperTwisting<+[] {
	return Control::SuperTwistingBuilder<float>()
		.Gains(4.0f, 13.86f)
		.Perturbation(4.0f)
		.FixedRate(1000);
}>;

int main() {
	return static_cast<int>(sizeof(Rejected) == 0);
}
