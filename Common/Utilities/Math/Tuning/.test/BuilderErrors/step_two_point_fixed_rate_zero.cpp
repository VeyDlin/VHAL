// expect: StepTwoPoint: the fixed rate must be finite and above zero
#include <Utilities/Math/Tuning/Model/StepTwoPoint.h>


// A sample rate of zero or less gives no sample time, so the configuration is refused.
using Rejected = Tuning::StepTwoPoint<+[] {
	return Tuning::StepTwoPointBuilder<float>()
		.Step(1.0f)
		.FixedRate(0.0f)
		.Samples(150)
		.Tail(10);
}>;

Rejected rejected;
