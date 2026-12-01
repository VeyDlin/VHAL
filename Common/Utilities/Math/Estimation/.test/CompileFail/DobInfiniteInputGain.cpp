// expect: the input gain b of at least the smallest normal number
#include <Utilities/Math/Estimation/Disturbance/Dob.h>
#include <limits>


// An infinite input gain has a reciprocal of zero, so the estimate would be zero with no error: it is refused when the observer is defined.
using Observer = Estimation::Dob<+[] {
	return Estimation::DobBuilder<float>().Nominal(10.0f, std::numeric_limits<float>::infinity()).QFilter(0.001f).FixedRate(10000);
}>;

int main() {
	Observer observer;
	return 0;
}
