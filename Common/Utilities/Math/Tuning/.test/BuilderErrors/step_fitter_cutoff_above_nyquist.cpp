// expect: StepFitter: the cut-off must be below half the sample rate
#include <Utilities/Math/Tuning/Model/StepFitter.h>


// A cut-off of 600 Hz at a rate of 1000 Hz is above the Nyquist limit, so the filter is refused.
using Rejected = Tuning::StepFitter<+[] {
	return Tuning::StepFitterBuilder<float>()
		.FixedRate(1000)
		.Filter(600.0f)
		.Samples(200)
		.Grid(16, 16);
}>;

Rejected rejected;
