// expect: the proportional gain must be finite
#include <Utilities/Math/Estimation/Orientation/Mahony.h>
#include <limits>


// An infinite proportional gain makes the correction infinite in the first step, so it is refused when the filter is defined.
using Attitude = Estimation::Mahony<+[] {
	return Estimation::MahonyBuilder<float>().Gains(std::numeric_limits<float>::infinity(), 0.0f);
}>;

int main() {
	Attitude attitude;
	attitude.Reset(Quaternion<float>{});
	return 0;
}
