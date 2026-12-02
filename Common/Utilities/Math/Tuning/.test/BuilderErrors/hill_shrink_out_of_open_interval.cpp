// expect: HillClimber: AdaptiveStep needs Shrink in the open interval from zero to one
#include <Utilities/Math/Tuning/Extremum/HillClimb.h>


// A shrink of zero makes the step vanish at the first reversal, outside the open interval, so the configuration is refused.
using Rejected = Tuning::HillClimber<+[] {
	return Tuning::HillClimberBuilder<float>()
		.Start(0.2f)
		.Step(0.05f)
		.AdaptiveStep(1.2f, 0.0f, 0.01f, 0.2f);
}>;

Rejected rejected;
