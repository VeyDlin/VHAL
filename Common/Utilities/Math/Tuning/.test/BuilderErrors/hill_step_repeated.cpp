// expect: HillClimber: give Step once
#include <Utilities/Math/Tuning/Extremum/HillClimb.h>


// A second step would replace the first without a word, so the configuration is refused.
using Rejected = Tuning::HillClimber<+[] {
	return Tuning::HillClimberBuilder<float>()
		.Start(0.0f)
		.Step(0.05f)
		.Step(0.1f);
}>;

Rejected rejected;
