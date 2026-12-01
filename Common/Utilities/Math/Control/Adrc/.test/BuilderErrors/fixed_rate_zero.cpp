// expect: ADRC: FixedRate needs a rate above zero
#include <Utilities/Math/Control/Adrc/Adrc.h>


// A zero tick rate has no period, so the builder refuses it itself, with the other builder messages.
using Rejected = Control::Adrc<+[] {
	return Control::AdrcBuilder<float>()
		.FirstOrder()
		.InputGain(1.0f)
		.Bandwidths(5.0f, 20.0f)
		.FixedRate(0);
}>;

int main() {
	Rejected loop;
	(void)loop;
	return 0;
}
