// expect: ADRC: SecondOrder is given twice
#include <Utilities/Math/Control/Adrc/Adrc.h>


// A repeated order call is refused as the other settings are, so the block has one order written once.
using Rejected = Control::Adrc<+[] {
	return Control::AdrcBuilder<float>()
		.SecondOrder()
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
