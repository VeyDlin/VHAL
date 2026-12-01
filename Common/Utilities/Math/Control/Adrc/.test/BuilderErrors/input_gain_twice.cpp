// expect: ADRC: InputGain is given twice
#include <Utilities/Math/Control/Adrc/Adrc.h>


// A second InputGain call would silently replace the first, so the configuration is refused.
using Rejected = Control::Adrc<+[] {
	return Control::AdrcBuilder<float>()
		.FirstOrder()
		.InputGain(1.0f)
		.InputGain(2.0f)
		.Bandwidths(5.0f, 20.0f)
		.FixedRate(1000);
}>;

int main() {
	Rejected loop;
	(void)loop;
	return 0;
}
