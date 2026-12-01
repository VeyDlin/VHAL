// expect: ADRC: choose FirstOrder or SecondOrder
#include <Utilities/Math/Control/Adrc/Adrc.h>


// A block without an order has no observer, so the configuration is refused. The disturbance clamp is given, and it needs the order.
using Rejected = Control::Adrc<+[] {
	return Control::AdrcBuilder<float>()
		.InputGain(1.0f)
		.Bandwidths(5.0f, 20.0f)
		.DisturbanceClamp(5.0f)
		.FixedRate(1000);
}>;

int main() {
	Rejected loop;
	(void)loop;
	return 0;
}
