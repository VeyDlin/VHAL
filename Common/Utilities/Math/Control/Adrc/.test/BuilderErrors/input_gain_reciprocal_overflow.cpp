// expect: ADRC: the reciprocal of InputGain must be finite
#include <Utilities/Math/Control/Adrc/Adrc.h>


// The gain 1e-39 is a float, but its reciprocal 1e39 is beyond the float range, so the block would store an infinity.
using Rejected = Control::Adrc<+[] {
	return Control::AdrcBuilder<float>()
		.FirstOrder()
		.InputGain(1e-39f)
		.Bandwidths(5.0f, 20.0f)
		.FixedRate(1000);
}>;

int main() {
	Rejected loop;
	(void)loop;
	return 0;
}
