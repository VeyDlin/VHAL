// expect: PID: Proportional is given twice
#include <Utilities/Math/PID/Controller.h>

using Bad = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(1.0f).Proportional(2.0f).FixedRate(1000);
}>;

Bad bad;
