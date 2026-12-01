// expect: StepFitter: FixedRate must be positive
#include <Utilities/Math/Tuning/Model/StepFitter.h>


// A sample rate of zero gives no time in seconds, so the configuration is refused.
using Rejected = Tuning::StepFitter<+[] {
	return Tuning::StepFitterBuilder<float>()
		.FixedRate(0)
		.Samples(200)
		.Grid(16, 16);
}>;

Rejected rejected;
