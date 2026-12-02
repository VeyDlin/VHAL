// expect: StepFitter: the grid needs from two to 64 time constants
#include <Utilities/Math/Tuning/Model/StepFitter.h>


// A grid of one time constant searches no time constant to compare, so the configuration is refused.
using Rejected = Tuning::StepFitter<+[] {
	return Tuning::StepFitterBuilder<float>()
		.FixedRate(1000)
		.Samples(200)
		.Grid(1, 4);
}>;

Rejected rejected;
