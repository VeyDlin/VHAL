// expect: HillClimber: the start must be finite
#include <Utilities/Math/Tuning/Extremum/HillClimb.h>
#include <limits>


// An infinite start is not a point of the objective, so the configuration is refused.
using Rejected = Tuning::HillClimber<+[] {
	return Tuning::HillClimberBuilder<float>()
		.Start(std::numeric_limits<float>::infinity())
		.Step(0.1f);
}>;

Rejected rejected;
