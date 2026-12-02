// expect: StepFitter: give a FixedRate
#include <Utilities/Math/Tuning/Model/StepFitter.h>


// The model is in seconds, and the rate that converts the samples is not given, so a fit without FixedRate is refused.
using Rejected = Tuning::StepFitter<+[] {
	return Tuning::StepFitterBuilder<float>()
		.Samples(200)
		.Grid(16, 16);
}>;

Rejected rejected;
