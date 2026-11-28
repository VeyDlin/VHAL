// expect: PID: BackCalculation needs OutputLimits
#include <Utilities/Math/PID/Controller.h>

using Bad = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(1.0f).Integral(1.0f).BackCalculation(0.5f).FixedRate(1000);
}>;

Bad bad;
