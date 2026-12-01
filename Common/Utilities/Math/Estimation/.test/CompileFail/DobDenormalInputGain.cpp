// expect: the input gain b of at least the smallest normal number
#include <Utilities/Math/Estimation/Disturbance/Dob.h>


// The input gain is divided into the estimate, so a denormal input gain, whose reciprocal overflows, is refused when the observer is defined.
using Observer = Estimation::Dob<+[] {
	return Estimation::DobBuilder<double>().Nominal(10.0, 1e-310).QFilter(0.001).FixedRate(10000);
}>;

int main() {
	Observer observer;
	return 0;
}
