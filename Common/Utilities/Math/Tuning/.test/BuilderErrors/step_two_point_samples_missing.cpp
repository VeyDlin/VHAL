// expect: StepTwoPoint: give Samples
#include <Utilities/Math/Tuning/Model/StepTwoPoint.h>


// A record with no length has no samples to read, so the configuration is refused.
using Rejected = Tuning::StepTwoPoint<+[] {
	return Tuning::StepTwoPointBuilder<float>()
		.Step(2.0f)
		.FixedRate(10.0f)
		.Tail(10);
}>;

Rejected rejected;
