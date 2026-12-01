// expect: the beta must be finite
#include <Utilities/Math/Estimation/Orientation/Madgwick.h>
#include <limits>


// An infinite beta times the gradient step is infinite or NaN, so it is refused when the filter is defined.
using Attitude = Estimation::Madgwick<+[] {
	return Estimation::MadgwickBuilder<float>().Beta(std::numeric_limits<float>::infinity());
}>;

int main() {
	Attitude attitude;
	attitude.Reset(Quaternion<float>{});
	return 0;
}
