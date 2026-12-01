// expect: SuperTwisting: the sign gain of Perturbation(L) must fit the number type
#include <Utilities/Math/Control/SlidingMode/SuperTwisting.h>


// The computed sign gain is 7 L = 4.2e38, beyond the float range, so the block would store an infinity.
using Rejected = Control::SuperTwisting<+[] {
	return Control::SuperTwistingBuilder<float>()
		.Perturbation(6e37f)
		.FixedRate(1000);
}>;

int main() {
	Rejected block;
	(void)block;
	return 0;
}
