// expect: RelayTuner: give Timeout once
#include <Utilities/Math/Tuning/Relay/RelayTuner.h>


// A second Timeout would replace the first, so the configuration is refused.
using Rejected = Tuning::RelayTuner<+[] {
	return Tuning::RelayTunerBuilder<float>()
		.Relay(2.0f, 0.5f, 0.0f)
		.Measure(3, 1)
		.Timeout(1000)
		.Timeout(2000)
		.FixedRate(1000.0f);
}>;

Rejected rejected;
