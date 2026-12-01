// expect: RelayTuner: the relay values must be finite
#include <Utilities/Math/Tuning/Relay/RelayTuner.h>
#include <limits>


// A bias that is not a number has no operating point, so the configuration is refused.
using Rejected = Tuning::RelayTuner<+[] {
	return Tuning::RelayTunerBuilder<float>()
		.Relay(2.0f, 0.5f, std::numeric_limits<float>::quiet_NaN())
		.Measure(3, 1)
		.Timeout(1000);
}>;

Rejected rejected;
