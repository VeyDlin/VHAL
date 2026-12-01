// expect: HillClimber: the step must lie between MinStep and MaxStep
#include <Utilities/Math/Tuning/Extremum/HillClimb.h>


// A first step above MaxStep is outside the limits the adaptive step keeps, so the configuration is refused.
using Rejected = Tuning::HillClimber<+[] {
	return Tuning::HillClimberBuilder<float>()
		.Start(0.2f)
		.Step(0.5f)
		.AdaptiveStep(1.2f, 0.5f, 0.01f, 0.2f);
}>;

Rejected rejected;
