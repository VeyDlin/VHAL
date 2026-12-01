// expect: the natural frequency must be finite
#include <Utilities/Math/Estimation/Pll/Pll.h>
#include <limits>


// An infinite natural frequency is refused with its own message, not as an unstable loop.
using Angle = Estimation::Pll<+[] {
	return Estimation::PllBuilder<float>().Bandwidth(std::numeric_limits<float>::infinity(), 0.707f).FixedRate(10000);
}>;

int main() {
	Angle pll;
	(void)pll;
	return 0;
}
