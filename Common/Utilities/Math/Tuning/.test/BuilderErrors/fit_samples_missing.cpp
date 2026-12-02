// expect: StepFitter: give Samples
#include <Utilities/Math/Tuning/Model/StepFitter.h>


// A fit with no record length has no samples to fit, so the configuration is refused.
using Rejected = Tuning::StepFitter<+[] {
	return Tuning::StepFitterBuilder<float>()
		.FixedRate(1000)
		.Grid(16, 16);
}>;

Rejected rejected;
