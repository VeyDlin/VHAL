// expect: StepTwoPoint: Samples needs at least eight samples
#include <Utilities/Math/Tuning/Model/StepTwoPoint.h>


// Fewer samples leave no room for a baseline, two crossings and a final value, so the configuration is refused.
using Rejected = Tuning::StepTwoPoint<+[] {
	return Tuning::StepTwoPointBuilder<float>()
		.Step(1.0f)
		.FixedRate(10.0f)
		.Samples(4)
		.Tail(1);
}>;

Rejected rejected;
