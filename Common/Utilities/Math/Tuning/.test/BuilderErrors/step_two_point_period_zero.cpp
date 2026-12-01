// expect: StepTwoPoint: the period must be finite and above zero
#include <Utilities/Math/Tuning/Model/StepTwoPoint.h>


// A sample period of zero or less puts every time at the same instant, so the configuration is refused.
using Rejected = Tuning::StepTwoPoint<+[] {
	return Tuning::StepTwoPointBuilder<float>()
		.Step(1.0f)
		.Period(0.0f)
		.Samples(150)
		.Tail(10);
}>;

Rejected rejected;
