// expect: ADRC: FixedRate is given twice
#include <Utilities/Math/Control/Adrc/Adrc.h>


// A second FixedRate call would silently replace the first, so the block would tick at the later rate with no diagnostic.
using Rejected = Control::Adrc<+[] {
	return Control::AdrcBuilder<float>()
		.FirstOrder()
		.InputGain(1.0f)
		.Bandwidths(5.0f, 20.0f)
		.FixedRate(1000)
		.FixedRate(100);
}>;

int main() {
	Rejected loop;
	(void)loop;
	return 0;
}
