// expect: StepFitter: Filter needs FixedRate
#include <Utilities/Math/Tuning/Model/StepFitter.h>


// A noise filter needs the sample rate, because its time constant is in samples: a Filter without FixedRate is refused.
using Rejected = Tuning::StepFitter<+[] {
	return Tuning::StepFitterBuilder<float>()
		.Filter(20.0f)
		.Samples(200)
		.Grid(16, 16);
}>;

Rejected rejected;
