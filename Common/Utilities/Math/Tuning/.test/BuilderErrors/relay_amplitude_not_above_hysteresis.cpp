// expect: RelayTuner: the relay amplitude must be above the hysteresis
#include <Utilities/Math/Tuning/Relay/RelayTuner.h>


// An amplitude equal to the hysteresis never switches the relay to its lower level, so the configuration is refused.
using Rejected = Tuning::RelayTuner<+[] {
	return Tuning::RelayTunerBuilder<float>()
		.Relay(0.5f, 0.5f, 0.0f)
		.Measure(3, 1)
		.Timeout(1000);
}>;

Rejected rejected;
