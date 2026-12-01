// expect: Smith: FirstOrder needs a time constant of at least half a period
#include <Utilities/Math/Control/Smith/SmithBuilder.h>


// Below half a period the model's pole is negative (a = (2 tau - 1) / (2 tau + 1) < 0): the model rings, and the bound on its output
// that the predictor's feedback relies on does not hold.
constexpr Control::SmithBuilder<float, Control::SmithTag::MaxDelay, Control::SmithTag::FirstOrder> Rejected =
	Control::SmithBuilder<float>()
	.MaxDelay(16)
	.FirstOrder(1.0f, 0.25f);

int main() {
	(void)Rejected;
	return 0;
}
