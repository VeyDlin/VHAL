// expect: RelayTuner: give a FixedRate
#include <Utilities/Math/Tuning/Relay/RelayTuner.h>


// The period is in seconds, and the tick rate that converts it is not given, so the configuration is refused.
using Rejected = Tuning::RelayTuner<+[] {
	return Tuning::RelayTunerBuilder<float>()
		.Relay(2.0f, 0.5f, 0.0f)
		.Measure(3, 1)
		.Timeout(1000);
}>;

Rejected rejected;
