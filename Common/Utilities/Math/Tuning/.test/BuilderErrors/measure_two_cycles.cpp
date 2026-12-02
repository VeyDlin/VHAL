// expect: RelayTuner: Measure needs at least three cycles
#include <Utilities/Math/Tuning/Relay/RelayTuner.h>


// The quality of the oscillation compares the cycles, so two are not enough to compare: the configuration is refused.
using Rejected = Tuning::RelayTuner<+[] {
	return Tuning::RelayTunerBuilder<float>()
		.Relay(2.0f, 0.5f, 0.0f)
		.Measure(2, 1)
		.Timeout(1000);
}>;

Rejected rejected;
