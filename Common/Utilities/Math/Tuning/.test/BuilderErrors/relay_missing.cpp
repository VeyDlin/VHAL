// expect: RelayTuner: give a Relay
#include <Utilities/Math/Tuning/Relay/RelayTuner.h>


// A tuner with no relay has no output to make the loop oscillate, so the configuration is refused.
using Rejected = Tuning::RelayTuner<+[] {
	return Tuning::RelayTunerBuilder<float>().Measure(3, 1).Timeout(1000);
}>;

Rejected rejected;
