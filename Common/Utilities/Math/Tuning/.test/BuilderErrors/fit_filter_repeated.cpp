// expect: StepFitter: give Filter once
#include <Utilities/Math/Tuning/Model/StepFitter.h>


// A second Filter would replace the cut-off, so the configuration is refused.
using Rejected = Tuning::StepFitter<+[] {
	return Tuning::StepFitterBuilder<float>()
		.FixedRate(1000)
		.Filter(20.0f)
		.Filter(10.0f)
		.Samples(200)
		.Grid(16, 16);
}>;

Rejected rejected;
