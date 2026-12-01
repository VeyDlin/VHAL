// expect: ADRC: OutputRateLimit needs a positive rate
#include <Utilities/Math/Control/Adrc/Adrc.h>


// A rate of zero would hold the applied input forever, so the configuration is refused.
using Rejected = Control::Adrc<+[] {
	return Control::AdrcBuilder<float>()
		.FirstOrder()
		.InputGain(1.0f)
		.Bandwidths(5.0f, 20.0f)
		.OutputRateLimit(0.0f)
		.FixedRate(1000);
}>;

int main() {
	Rejected loop;
	(void)loop;
	return 0;
}
