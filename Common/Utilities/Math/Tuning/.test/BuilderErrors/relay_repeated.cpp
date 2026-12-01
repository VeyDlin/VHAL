// expect: RelayTuner: give Relay once
#include <Utilities/Math/Tuning/Relay/RelayTuner.h>


// Two relays would make the output ambiguous, so the second call is refused.
using Rejected = Tuning::RelayTuner<+[] {
	return Tuning::RelayTunerBuilder<float>()
		.Relay(2.0f, 0.5f, 0.0f)
		.Relay(1.0f, 0.1f, 0.0f)
		.Measure(3, 1)
		.Timeout(1000);
}>;

Rejected rejected;
