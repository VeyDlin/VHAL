// expect: HillClimber: give a Step
#include <Utilities/Math/Tuning/Extremum/HillClimb.h>


// A climb with no step never moves, so the configuration is refused.
using Rejected = Tuning::HillClimber<+[] {
	return Tuning::HillClimberBuilder<float>()
		.Start(0.0f);
}>;

Rejected rejected;
