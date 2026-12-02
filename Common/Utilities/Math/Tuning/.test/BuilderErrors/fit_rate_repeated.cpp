// expect: StepFitter: give FixedRate once
#include <Utilities/Math/Tuning/Model/StepFitter.h>


// Two sample rates would leave the unit of the model open, so the second call is refused.
using Rejected = Tuning::StepFitter<+[] {
	return Tuning::StepFitterBuilder<float>()
		.FixedRate(1000)
		.FixedRate(500)
		.Samples(200)
		.Grid(16, 16);
}>;

Rejected rejected;
