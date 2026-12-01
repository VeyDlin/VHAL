// expect: RelayTuner: the fixed rate must be positive
#include <Utilities/Math/Tuning/Relay/RelayTuner.h>


// A rate of zero has no period in seconds, so the configuration is refused.
using Rejected = Tuning::RelayTuner<+[] {
	return Tuning::RelayTunerBuilder<float>()
		.Relay(2.0f, 0.5f, 0.0f)
		.Measure(3, 1)
		.Timeout(1000)
		.FixedRate(0.0f);
}>;

Rejected rejected;
