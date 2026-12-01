// expect: ADRC: OutputLimits minimum is above its maximum
#include <Utilities/Math/Control/Adrc/Adrc.h>


// A minimum above the maximum is refused when the builder is formed.
using Rejected = Control::Adrc<+[] {
	return Control::AdrcBuilder<float>()
		.SecondOrder()
		.InputGain(1.0f)
		.Bandwidths(20.0f, 100.0f)
		.OutputLimits(1.0f, -1.0f)
		.FixedRate(1000);
}>;

int main() {
	Rejected loop;
	(void)loop;
	return 0;
}
