// expect: ADRC: the observer bandwidth times the tick must be below 2
#include <Utilities/Math/Control/Adrc/Adrc.h>


// The observer steps by forward Euler, and its error has the eigenvalue 1 - h wo. At h wo = 3 (3000 1/s at 1 kHz) that is -2, outside
// the unit circle, so the error grows: the configuration is refused.
using Rejected = Control::Adrc<+[] {
	return Control::AdrcBuilder<float>()
		.SecondOrder()
		.InputGain(1.0f)
		.Bandwidths(20.0f, 3000.0f)
		.FixedRate(1000);
}>;

int main() {
	Rejected loop;
	(void)loop;
	return 0;
}
