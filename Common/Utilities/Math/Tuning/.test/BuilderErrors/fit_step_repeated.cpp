// expect: StepFitter: give Step once
#include <Utilities/Math/Tuning/Model/StepFitter.h>


// A second Step would replace the size of the step, so the configuration is refused.
using Rejected = Tuning::StepFitter<+[] {
	return Tuning::StepFitterBuilder<float>()
		.Step(1.0f)
		.Step(2.0f)
		.FixedRate(1000)
		.Samples(200)
		.Grid(16, 16);
}>;

Rejected rejected;
