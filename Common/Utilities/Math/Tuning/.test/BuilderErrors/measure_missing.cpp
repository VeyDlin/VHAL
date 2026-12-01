// expect: RelayTuner: give a Measure
#include <Utilities/Math/Tuning/Relay/RelayTuner.h>


// A run with no measure has no cycles to average, so the configuration is refused.
using Rejected = Tuning::RelayTuner<+[] {
	return Tuning::RelayTunerBuilder<float>()
		.Relay(2.0f, 0.5f, 0.0f)
		.Timeout(1000);
}>;

Rejected rejected;
