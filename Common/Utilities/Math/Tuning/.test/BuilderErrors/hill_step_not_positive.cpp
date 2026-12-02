// expect: HillClimber: the step must be positive
#include <Utilities/Math/Tuning/Extremum/HillClimb.h>


// A step of zero, or a negative one, does not climb, so the configuration is refused.
using Rejected = Tuning::HillClimber<+[] {
	return Tuning::HillClimberBuilder<float>()
		.Start(0.0f)
		.Step(0.0f);
}>;

Rejected rejected;
