// expect: StepFitter: the step must be finite and not zero
#include <Utilities/Math/Tuning/Model/StepFitter.h>


// A step of zero has no response to fit, so the gain would be a division by zero, and the configuration is refused.
using Rejected = Tuning::StepFitter<+[] {
	return Tuning::StepFitterBuilder<float>()
		.Step(0.0f)
		.FixedRate(1000)
		.Samples(200)
		.Grid(16, 16);
}>;

Rejected rejected;
