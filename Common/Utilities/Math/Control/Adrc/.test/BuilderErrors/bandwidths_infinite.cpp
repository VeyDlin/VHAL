// expect: ADRC: Bandwidths must be finite
#include <Utilities/Math/Control/Adrc/Adrc.h>
#include <limits>


// An infinite control bandwidth makes kp infinite, and the run-time SetControlBandwidth refuses it, so the builder refuses it too.
using Rejected = Control::Adrc<+[] {
	return Control::AdrcBuilder<float>()
		.FirstOrder()
		.InputGain(1.0f)
		.Bandwidths(std::numeric_limits<float>::infinity(), 20.0f)
		.FixedRate(1000);
}>;

int main() {
	Rejected loop;
	(void)loop;
	return 0;
}
