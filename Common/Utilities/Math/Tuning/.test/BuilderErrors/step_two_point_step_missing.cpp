// expect: StepTwoPoint: give a Step
#include <Utilities/Math/Tuning/Model/StepTwoPoint.h>


// Without the size of the step the gain has no unit, so the configuration is refused.
using Rejected = Tuning::StepTwoPoint<+[] {
	return Tuning::StepTwoPointBuilder<float>()
		.FixedRate(10.0f)
		.Samples(150)
		.Tail(10);
}>;

Rejected rejected;
