// expect: with a bound above zero
#include <Utilities/Math/Estimation/Differentiator/Levant.h>


// A Lipschitz bound of zero makes the sign term vanish, so the differentiator is refused when it is defined.
using Derivative = Estimation::Levant<+[] {
	return Estimation::LevantBuilder<float>().Order1(0.0f).FixedRate(10000);
}>;

int main() {
	Derivative derivative;
	(void)derivative;
	return 0;
}
