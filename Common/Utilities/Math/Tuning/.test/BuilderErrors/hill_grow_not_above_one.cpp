// expect: HillClimber: AdaptiveStep needs Grow above one
#include <Utilities/Math/Tuning/Extremum/HillClimb.h>


// A step that does not grow on an improvement can not leave a stalled point, so the configuration is refused.
using Rejected = Tuning::HillClimber<+[] {
	return Tuning::HillClimberBuilder<float>()
		.Start(0.2f)
		.Step(0.05f)
		.AdaptiveStep(1.0f, 0.5f, 0.01f, 0.2f);
}>;

Rejected rejected;
