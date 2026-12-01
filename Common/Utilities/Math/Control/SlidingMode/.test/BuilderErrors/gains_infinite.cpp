// expect: SuperTwisting: Gains needs finite gains k1 and k2
#include <Utilities/Math/Control/SlidingMode/SuperTwistingBuilder.h>
#include <limits>


// An infinite square-root gain passes the positive test, and with Perturbation(4) the condition would pass too (L / k1^2 is then zero),
// so the builder refuses it as the run-time SetGains does.
constexpr Control::SuperTwistingBuilder<float, Control::SuperTwistingTag::Gains, Control::SuperTwistingTag::Perturbation,
	Control::SuperTwistingTag::FixedRate> Rejected =
	Control::SuperTwistingBuilder<float>()
	.Gains(std::numeric_limits<float>::infinity(), 20.0f)
	.Perturbation(4.0f)
	.FixedRate(1000);

int main() {
	(void)Rejected;
	return 0;
}
