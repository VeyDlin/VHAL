// expect: RelayTuner: the timeout must be at least one tick
#include <Utilities/Math/Tuning/Relay/RelayTuner.h>


// A timeout of no tick ends the run before its first step, so the configuration is refused.
using Rejected = Tuning::RelayTuner<+[] {
	return Tuning::RelayTunerBuilder<float>()
		.Relay(2.0f, 0.5f, 0.0f)
		.Measure(3, 1)
		.Timeout(0);
}>;

Rejected rejected;
