// expect: Beta(beta)
#include <Utilities/Math/Estimation/Orientation/Madgwick.h>


// The gain beta is required: a builder with the magnetometer alone is refused when the filter is defined.
using Attitude = Estimation::Madgwick<+[] {
	return Estimation::MadgwickBuilder<float>().Magnetometer();
}>;

int main() {
	Attitude attitude;
	attitude.Reset(Quaternion<float>{});
	return 0;
}
