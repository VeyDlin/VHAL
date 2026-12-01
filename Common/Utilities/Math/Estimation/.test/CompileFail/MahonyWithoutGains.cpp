// expect: Gains(proportional
#include <Utilities/Math/Estimation/Orientation/Mahony.h>


// The filter has no gains without Gains(proportional, integral): a builder with the modules alone is refused when the filter is defined.
using Attitude = Estimation::Mahony<+[] {
	return Estimation::MahonyBuilder<float>().Magnetometer();
}>;

int main() {
	Attitude attitude;
	attitude.Reset(Quaternion<float>{});
	return 0;
}
