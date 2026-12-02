// expect: StepTwoPoint: give Step once
#include <Utilities/Math/Tuning/Model/StepTwoPoint.h>


// A second step would silently replace the first, so the configuration is refused.
using Rejected = Tuning::StepTwoPoint<+[] {
	return Tuning::StepTwoPointBuilder<float>()
		.Step(1.0f)
		.Step(2.0f)
		.FixedRate(10.0f)
		.Samples(150)
		.Tail(10);
}>;

Rejected rejected;
