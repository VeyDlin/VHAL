// expect: StepTwoPoint: give Period once
#include <Utilities/Math/Tuning/Model/StepTwoPoint.h>


// A second Period would replace the sample period, so the configuration is refused.
using Rejected = Tuning::StepTwoPoint<+[] {
	return Tuning::StepTwoPointBuilder<float>()
		.Step(2.0f)
		.Period(0.1f)
		.Period(0.2f)
		.Samples(200)
		.Tail(10);
}>;

Rejected rejected;
