// expect: SetRateLimit
#include <Utilities/Math/Control/Adrc/Adrc.h>


// Without OutputRateLimit the block has no rate setter, so the call does not compile.
using Plain = Control::Adrc<+[] {
	return Control::AdrcBuilder<float>()
		.FirstOrder()
		.InputGain(1.0f)
		.Bandwidths(5.0f, 20.0f)
		.FixedRate(1000);
}>;

int main() {
	Plain loop;
	loop.SetRateLimit(2.0f);
	return 0;
}
