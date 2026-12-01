// expect: StepFitter: give Grid once
#include <Utilities/Math/Tuning/Model/StepFitter.h>


// A second Grid would replace the search grid, so the configuration is refused.
using Rejected = Tuning::StepFitter<+[] {
	return Tuning::StepFitterBuilder<float>()
		.FixedRate(1000)
		.Samples(200)
		.Grid(16, 16)
		.Grid(8, 8);
}>;

Rejected rejected;
