// expect: RelayTuner: give Measure once
#include <Utilities/Math/Tuning/Relay/RelayTuner.h>


// A second Measure would replace the cycle count that the first one gave, so the configuration is refused.
using Rejected = Tuning::RelayTuner<+[] {
	return Tuning::RelayTunerBuilder<float>()
		.Relay(2.0f, 0.5f, 0.0f)
		.Measure(3, 1)
		.Measure(4, 1)
		.Timeout(1000)
		.FixedRate(1000.0f);
}>;

Rejected rejected;
