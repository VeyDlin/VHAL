// expect: the output gain a must be finite
#include <Utilities/Math/Estimation/Disturbance/Dob.h>
#include <limits>


// An infinite output gain makes the nominal model infinite, so it is refused when the observer is defined.
using Observer = Estimation::Dob<+[] {
	return Estimation::DobBuilder<float>().Nominal(std::numeric_limits<float>::infinity(), 1.0f).QFilter(0.001f).FixedRate(10000);
}>;

int main() {
	Observer observer;
	return 0;
}
