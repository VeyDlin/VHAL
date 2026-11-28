// expect: PID: DerivativeFilter needs Derivative
#include <Utilities/Math/PID/Controller.h>

using Bad = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(1.0f).DerivativeFilter(40.0f).FixedRate(1000);
}>;

Bad bad;
