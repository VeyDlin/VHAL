// expect: Smith: FirstOrder needs a positive gain and time constant
#include <Utilities/Math/Control/Smith/SmithBuilder.h>


// A zero gain is no model: the predictor's feedback would be the measurement alone.
constexpr auto Rejected =Control::SmithBuilder<float>()
	.MaxDelay(16)
	.FirstOrder(0.0f, 2.0f);

int main() {
	(void)Rejected;
	return 0;
}
