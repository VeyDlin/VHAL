// expect: PID: FixedRate period rounds to zero in the number type
#include <Utilities/Math/PID/Controller.h>
#include <Utilities/Math/IQMath/IQ.h>

// A rate of 10^8 Hz has a period of 10^-8 s, which is 0.17 LSB of iq24: the sampling time would be zero in the type.
using Bad = PID::Controller<+[] {
	return PID::Builder<iq24>().Proportional(1.0f).FixedRate(100000000);
}>;

Bad bad;
