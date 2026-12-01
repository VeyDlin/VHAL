// expect: SuperTwisting: OutputLimits minimum is above its maximum
#include <Utilities/Math/Control/SlidingMode/SuperTwistingBuilder.h>


// An inverted pair of limits holds no value.
constexpr Control::SuperTwistingBuilder<float, Control::SuperTwistingTag::Gains, Control::SuperTwistingTag::OutputLimits,
	Control::SuperTwistingTag::FixedRate> Rejected = Control::SuperTwistingBuilder<float>()
	.Gains(1.0f, 0.5f)
	.OutputLimits(10.0f, -10.0f)
	.FixedRate(1000);

int main() {
	(void)Rejected;
	return 0;
}
