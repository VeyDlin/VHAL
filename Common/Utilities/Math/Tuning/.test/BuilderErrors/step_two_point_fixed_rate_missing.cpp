// expect: StepTwoPoint: give a FixedRate
#include <Utilities/Math/Tuning/Model/StepTwoPoint.h>


// Without the sample rate the time constant has no unit in seconds, so the configuration is refused.
using Rejected = Tuning::StepTwoPoint<+[] {
	return Tuning::StepTwoPointBuilder<float>()
		.Step(1.0f)
		.Samples(150)
		.Tail(10);
}>;

Rejected rejected;
