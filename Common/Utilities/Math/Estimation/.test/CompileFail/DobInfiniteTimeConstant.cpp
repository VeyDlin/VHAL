// expect: the time constant must be finite
#include <Utilities/Math/Estimation/Disturbance/Dob.h>
#include <limits>


// An infinite time constant gives the Q filter a gain of zero: the estimate would stay at zero with no error, so it is refused.
using Observer = Estimation::Dob<+[] {
	return Estimation::DobBuilder<float>().Nominal(10.0f, 1.0f).QFilter(std::numeric_limits<float>::infinity()).FixedRate(10000);
}>;

int main() {
	Observer observer;
	return 0;
}
