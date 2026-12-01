// expect: StepFitter: give Grid
#include <Utilities/Math/Tuning/Model/StepFitter.h>


// The search grid has no default, so a fit without Grid is refused.
using Rejected = Tuning::StepFitter<+[] {
	return Tuning::StepFitterBuilder<float>()
		.Samples(200);
}>;

Rejected rejected;
