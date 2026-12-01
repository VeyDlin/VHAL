// expect: RelayTuner: the hysteresis must not be negative
#include <Utilities/Math/Tuning/Relay/RelayTuner.h>


// A negative hysteresis has no band, so the relay would chatter. The configuration is refused.
using Rejected = Tuning::RelayTuner<+[] {
	return Tuning::RelayTunerBuilder<float>()
		.Relay(2.0f, -0.5f, 0.0f)
		.Measure(3, 1)
		.Timeout(1000);
}>;

Rejected rejected;
