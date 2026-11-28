// expect: PID: CyclicInput span is beyond the range of the number type
#include <Utilities/Math/PID/Controller.h>
#include <Utilities/Math/IQMath/IQ.h>

using Bad = PID::Controller<+[] {
	return PID::Builder<iq24>().Proportional(1.0f).CyclicInput(-100.0f, 100.0f).FixedRate(1000);
}>;

Bad bad;
