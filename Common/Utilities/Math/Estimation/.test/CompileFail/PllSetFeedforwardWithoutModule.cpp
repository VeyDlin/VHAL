// expect: SetFeedforward
#include <Utilities/Math/Estimation/Pll/Pll.h>


// The acceleration input exists only with the Feedforward module: without it the loop has no input and no setter for one.
using Angle = Estimation::Pll<+[] {
	return Estimation::PllBuilder<float>().Bandwidth(50.0f, 0.707f).FixedRate(10000);
}>;

int main() {
	Angle pll;
	pll.SetFeedforward(1.0f);
	return 0;
}
