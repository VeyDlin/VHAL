// expect: ADRC: the second order gain wc squared must fit the number type
#include <Utilities/Math/Control/Adrc/Adrc.h>


// The second order gain kp = wc^2 is 1e40, beyond the float range, so the configuration is refused.
using Rejected = Control::Adrc<+[] {
	return Control::AdrcBuilder<float>()
		.SecondOrder()
		.InputGain(1.0f)
		.Bandwidths(1e20f, 20.0f)
		.FixedRate(1000);
}>;

int main() {
	Rejected loop;
	(void)loop;
	return 0;
}
