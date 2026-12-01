// expect: RelayTuner: give a Timeout
#include <Utilities/Math/Tuning/Relay/RelayTuner.h>


// A run with no timeout may never end when the loop does not oscillate, so the configuration is refused.
using Rejected = Tuning::RelayTuner<+[] {
	return Tuning::RelayTunerBuilder<float>()
		.Relay(2.0f, 0.5f, 0.0f)
		.Measure(3, 1);
}>;

Rejected rejected;
