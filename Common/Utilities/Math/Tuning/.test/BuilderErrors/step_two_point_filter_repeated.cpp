// expect: StepTwoPoint: give Filter once
#include <Utilities/Math/Tuning/Model/StepTwoPoint.h>


// A second filter cut-off would replace the first without a word, so the configuration is refused.
using Rejected = Tuning::StepTwoPoint<+[] {
	return Tuning::StepTwoPointBuilder<float>()
		.Step(1.0f)
		.FixedRate(10.0f)
		.Samples(150)
		.Tail(10)
		.Filter(20.0f)
		.Filter(30.0f);
}>;

Rejected rejected;
