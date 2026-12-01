// expect: ADRC: InputGain must be finite
#include <Utilities/Math/Control/Adrc/Adrc.h>
#include <limits>


// A NaN input gain is not zero, so only the finiteness check refuses it.
using Rejected = Control::Adrc<+[] {
	return Control::AdrcBuilder<float>()
		.FirstOrder()
		.InputGain(std::numeric_limits<float>::quiet_NaN())
		.Bandwidths(5.0f, 20.0f)
		.FixedRate(1000);
}>;

int main() {
	Rejected loop;
	(void)loop;
	return 0;
}
