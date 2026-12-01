// expect: StepTwoPoint: give FixedRate once
#include <Utilities/Math/Tuning/Model/StepTwoPoint.h>


// A second FixedRate would replace the sample rate, so the configuration is refused.
using Rejected = Tuning::StepTwoPoint<+[] {
	return Tuning::StepTwoPointBuilder<float>()
		.Step(2.0f)
		.FixedRate(10.0f)
		.FixedRate(5.0f)
		.Samples(200)
		.Tail(10);
}>;

Rejected rejected;
