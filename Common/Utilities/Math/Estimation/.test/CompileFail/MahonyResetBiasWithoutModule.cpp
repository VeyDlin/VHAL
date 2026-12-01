// expect: ResetBias
#include <Utilities/Math/Estimation/Orientation/Mahony.h>


// The bias is cleared only by a filter with the GyroBias module: without it, ResetBias() has no bias to clear and is not declared.
using Attitude = Estimation::Mahony<+[] {
	return Estimation::MahonyBuilder<float>().Gains(1.0f, 0.0f);
}>;

int main() {
	Attitude attitude;
	attitude.ResetBias();
	return 0;
}
