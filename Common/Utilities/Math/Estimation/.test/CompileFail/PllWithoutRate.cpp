// expect: PLL: FixedRate(hz) is required
#include <Utilities/Math/Estimation/Pll/Pll.h>


// The sampling period is the inverse of FixedRate, so a loop without a rate has no period and is refused.
using Angle = Estimation::Pll<+[] {
	return Estimation::PllBuilder<float>().Bandwidth(50.0f, 0.707f);
}>;

int main() {
	Angle pll;
	(void)pll;
	return 0;
}
