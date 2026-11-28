// expect: PID: BackCalculation gain must be below 2 / Ts
#include <Utilities/Math/PID/Controller.h>

using Bad = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(1.0f).Integral(1.0f).OutputLimits(-1.0f, 1.0f).BackCalculation(2000.0f).FixedRate(1000);
}>;

Bad bad;
