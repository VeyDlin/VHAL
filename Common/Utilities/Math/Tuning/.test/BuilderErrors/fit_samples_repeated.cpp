// expect: StepFitter: give Samples once
#include <Utilities/Math/Tuning/Model/StepFitter.h>


// A second record length would replace the first, so the configuration is refused.
using Rejected = Tuning::StepFitter<+[] {
	return Tuning::StepFitterBuilder<float>()
		.FixedRate(1000)
		.Samples(200)
		.Samples(100)
		.Grid(16, 16);
}>;

Rejected rejected;
