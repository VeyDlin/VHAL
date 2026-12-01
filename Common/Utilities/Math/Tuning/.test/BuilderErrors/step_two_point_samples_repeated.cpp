// expect: StepTwoPoint: give Samples once
#include <Utilities/Math/Tuning/Model/StepTwoPoint.h>


// A second count of samples would replace the first without a word, so the configuration is refused.
using Rejected = Tuning::StepTwoPoint<+[] {
	return Tuning::StepTwoPointBuilder<float>()
		.Step(1.0f)
		.FixedRate(10.0f)
		.Samples(150)
		.Samples(200)
		.Tail(10);
}>;

Rejected rejected;
