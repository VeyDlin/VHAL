// expect: needs GyroBias()
#include <Utilities/Math/Estimation/Orientation/Mahony.h>


// The integral gain has no effect without the GyroBias module, so a non-zero integral gain without it is refused.
using Attitude = Estimation::Mahony<+[] {
	return Estimation::MahonyBuilder<float>().Gains(1.0f, 0.3f);
}>;

int main() {
	Attitude attitude;
	attitude.Reset(Quaternion<float>{});
	return 0;
}
