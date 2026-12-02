// expect: StepFitter: the cut-off must be positive
#include <Utilities/Math/Tuning/Model/StepFitter.h>


// A noise filter with a cut-off of zero has an infinite time constant, so the configuration is refused.
using Rejected = Tuning::StepFitter<+[] {
	return Tuning::StepFitterBuilder<float>()
		.FixedRate(1000)
		.Filter(0.0f)
		.Samples(200)
		.Grid(16, 16);
}>;

Rejected rejected;
