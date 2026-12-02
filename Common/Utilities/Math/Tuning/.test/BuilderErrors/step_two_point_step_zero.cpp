// expect: StepTwoPoint: the step must be finite and not zero
#include <Utilities/Math/Tuning/Model/StepTwoPoint.h>


// A step of zero produces no response to divide by, so the configuration is refused.
using Rejected = Tuning::StepTwoPoint<+[] {
	return Tuning::StepTwoPointBuilder<float>()
		.Step(0.0f)
		.FixedRate(10.0f)
		.Samples(150)
		.Tail(10);
}>;

Rejected rejected;
