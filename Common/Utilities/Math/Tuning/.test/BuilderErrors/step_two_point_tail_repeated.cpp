// expect: StepTwoPoint: give Tail once
#include <Utilities/Math/Tuning/Model/StepTwoPoint.h>


// A second Tail would replace the tail length, so the configuration is refused.
using Rejected = Tuning::StepTwoPoint<+[] {
	return Tuning::StepTwoPointBuilder<float>()
		.Step(2.0f)
		.FixedRate(10.0f)
		.Samples(200)
		.Tail(10)
		.Tail(20);
}>;

Rejected rejected;
