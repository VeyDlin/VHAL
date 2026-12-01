// expect: StepTwoPoint: give a Period
#include <Utilities/Math/Tuning/Model/StepTwoPoint.h>


// Without the sample period the time constant has no unit, so the configuration is refused.
using Rejected = Tuning::StepTwoPoint<+[] {
	return Tuning::StepTwoPointBuilder<float>()
		.Step(1.0f)
		.Samples(150)
		.Tail(10);
}>;

Rejected rejected;
