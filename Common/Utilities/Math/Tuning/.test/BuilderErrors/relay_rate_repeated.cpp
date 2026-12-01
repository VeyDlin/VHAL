// expect: RelayTuner: give FixedRate once
#include <Utilities/Math/Tuning/Relay/RelayTuner.h>


// Two tick rates would leave the period's unit open, so the second call is refused.
using Rejected = Tuning::RelayTuner<+[] {
	return Tuning::RelayTunerBuilder<float>()
		.Relay(2.0f, 0.5f, 0.0f)
		.Measure(3, 1)
		.Timeout(1000)
		.FixedRate(1000.0f)
		.FixedRate(500.0f);
}>;

Rejected rejected;
