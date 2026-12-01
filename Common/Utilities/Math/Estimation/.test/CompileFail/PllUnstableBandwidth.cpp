// expect: PLL: the loop is unstable
#include <Utilities/Math/Estimation/Pll/Pll.h>


// A natural frequency of 3 kHz at a rate of 10 kHz gives c = wn Ts = 1.885, above 2 zeta = 1.414: the Euler loop is unstable.
using Angle = Estimation::Pll<+[] {
	return Estimation::PllBuilder<float>().Bandwidth(3000.0f, 0.707f).FixedRate(10000);
}>;

int main() {
	Angle pll;
	(void)pll;
	return 0;
}
