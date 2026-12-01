// expect: Smith: NominalDelay needs 1 to MaxDelay steps
#include <Utilities/Math/Control/Smith/SmithBuilder.h>


// A delay of zero periods is no delay line: the nominal delay starts at one period.
constexpr Control::SmithBuilder<float, Control::SmithTag::MaxDelay, Control::SmithTag::FirstOrder, Control::SmithTag::NominalDelay> Rejected =
	Control::SmithBuilder<float>()
	.MaxDelay(16)
	.FirstOrder(1.0f, 2.0f)
	.NominalDelay(0);

int main() {
	(void)Rejected;
	return 0;
}
