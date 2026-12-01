// expect: Smith: MaxDelay needs at least one step
#include <Utilities/Math/Control/Smith/SmithBuilder.h>


// A buffer of zero steps holds no model output, so the delay line has no capacity.
constexpr Control::SmithBuilder<float, Control::SmithTag::MaxDelay> Rejected = Control::SmithBuilder<float>()
	.MaxDelay(0);

int main() {
	(void)Rejected;
	return 0;
}
