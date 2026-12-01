// expect: Smith: NominalDelay needs 1 to MaxDelay steps
#include <Utilities/Math/Control/Smith/SmithBuilder.h>


// The nominal delay is a line of the buffer's size at most: 17 periods do not fit a buffer of 16.
constexpr auto Rejected =Control::SmithBuilder<float>()
	.MaxDelay(16)
	.FirstOrder(1.0f, 2.0f)
	.NominalDelay(17);

int main() {
	(void)Rejected;
	return 0;
}
