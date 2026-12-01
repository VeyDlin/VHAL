// expect: SuperTwisting: Gains needs positive gains k1 and k2
#include <Utilities/Math/Control/SlidingMode/SuperTwistingBuilder.h>


// A zero sign gain gives no switching term: the integrator would never move, so the block could not reject a perturbation.
constexpr Control::SuperTwistingBuilder<float, Control::SuperTwistingTag::Gains, Control::SuperTwistingTag::FixedRate> Rejected =
	Control::SuperTwistingBuilder<float>()
	.Gains(1.0f, 0.0f)
	.FixedRate(1000);

int main() {
	(void)Rejected;
	return 0;
}
