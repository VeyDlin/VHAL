// expect: HillClimber: give Start once
#include <Utilities/Math/Tuning/Extremum/HillClimb.h>


// A second start would replace the first, so the configuration is refused.
using Rejected = Tuning::HillClimber<+[] {
	return Tuning::HillClimberBuilder<float>()
		.Start(0.0f)
		.Start(1.0f)
		.Step(0.1f);
}>;

Rejected rejected;
