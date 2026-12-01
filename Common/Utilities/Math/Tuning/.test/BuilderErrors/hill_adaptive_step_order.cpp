// expect: HillClimber: AdaptiveStep needs 0 < MinStep <= MaxStep
#include <Utilities/Math/Tuning/Extremum/HillClimb.h>


// A minimum step of zero would let the step vanish, so the adaptive step is refused. Grow times Shrink is 0.8, below one, and the
// step 0.05 lies between the limits, so this is the only rule broken.
using Rejected = Tuning::HillClimber<+[] {
	return Tuning::HillClimberBuilder<float>()
		.Start(0.0f)
		.Step(0.05f)
		.AdaptiveStep(2.0f, 0.4f, 0.0f, 1.0f);
}>;

Rejected rejected;
