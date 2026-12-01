// expect: Order1(bound)
#include <Utilities/Math/Estimation/Differentiator/Levant.h>


// The differentiator has no order without Order1: a builder with the rate alone is refused when the differentiator is defined.
using Slope = Estimation::Levant<+[] {
	return Estimation::LevantBuilder<float>().FixedRate(10000);
}>;

int main() {
	Slope slope;
	slope.Update(0.0f);
	return 0;
}
