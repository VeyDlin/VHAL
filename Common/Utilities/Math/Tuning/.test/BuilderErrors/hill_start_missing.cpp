// expect: HillClimber: give a Start
#include <Utilities/Math/Tuning/Extremum/HillClimb.h>


// A climb with no start has no point to climb from, so the configuration is refused.
using Rejected = Tuning::HillClimber<+[] {
	return Tuning::HillClimberBuilder<float>()
		.Step(0.1f);
}>;

Rejected rejected;
