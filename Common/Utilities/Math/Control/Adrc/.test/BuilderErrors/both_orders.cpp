// expect: ADRC: choose FirstOrder or SecondOrder
#include <Utilities/Math/Control/Adrc/Adrc.h>


// Two orders in one configuration are refused: the observer has one order.
using Rejected = Control::Adrc<+[] {
	return Control::AdrcBuilder<float>()
		.FirstOrder()
		.SecondOrder()
		.InputGain(1.0f)
		.Bandwidths(5.0f, 20.0f)
		.FixedRate(1000);
}>;

int main() {
	Rejected loop;
	(void)loop;
	return 0;
}
