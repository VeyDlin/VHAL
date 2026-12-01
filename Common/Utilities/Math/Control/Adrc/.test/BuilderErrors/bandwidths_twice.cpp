// expect: ADRC: Bandwidths is given twice
#include <Utilities/Math/Control/Adrc/Adrc.h>


// A second Bandwidths call would silently replace the first, so the configuration is refused.
using Rejected = Control::Adrc<+[] {
	return Control::AdrcBuilder<float>()
		.FirstOrder()
		.InputGain(1.0f)
		.Bandwidths(5.0f, 20.0f)
		.Bandwidths(9.0f, 30.0f)
		.FixedRate(1000);
}>;

int main() {
	Rejected loop;
	(void)loop;
	return 0;
}
