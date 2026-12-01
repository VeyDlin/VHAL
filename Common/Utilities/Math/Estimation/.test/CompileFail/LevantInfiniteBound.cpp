// expect: the bound must be finite
#include <Utilities/Math/Estimation/Differentiator/Levant.h>
#include <limits>


// An infinite Lipschitz bound makes the first step infinite or NaN, so it is refused when the differentiator is defined.
using Derivative = Estimation::Levant<+[] {
	return Estimation::LevantBuilder<float>().Order1(std::numeric_limits<float>::infinity()).FixedRate(10000);
}>;

int main() {
	Derivative derivative;
	(void)derivative;
	return 0;
}
