// expect: HillClimber: give AdaptiveStep once
#include <Utilities/Math/Tuning/Extremum/HillClimb.h>


// A second AdaptiveStep would replace the step limits, so the configuration is refused.
using Rejected = Tuning::HillClimber<+[] {
	return Tuning::HillClimberBuilder<float>()
		.Start(0.0f)
		.AdaptiveStep(2.0f, 0.5f, 0.01f, 1.0f)
		.AdaptiveStep(2.0f, 0.5f, 0.01f, 1.0f);
}>;

Rejected rejected;
