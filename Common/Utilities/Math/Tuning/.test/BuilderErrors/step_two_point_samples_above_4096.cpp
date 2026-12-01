// expect: StepTwoPoint: Samples must be at most 4096
#include <Utilities/Math/Tuning/Model/StepTwoPoint.h>


// A record longer than the 4096 samples the fit is sized for is refused.
using Rejected = Tuning::StepTwoPoint<+[] {
	return Tuning::StepTwoPointBuilder<float>()
		.Step(2.0f)
		.Period(0.1f)
		.Samples(5000)
		.Tail(10);
}>;

Rejected rejected;
