// expect: StepTwoPoint: the step must be finite and not zero
#include <Utilities/Math/Tuning/Model/StepTwoPoint.h>
#include <limits>


// A step that is not a number gives a gain that is not a number, so the configuration is refused.
using Rejected = Tuning::StepTwoPoint<+[] {
	return Tuning::StepTwoPointBuilder<float>()
		.Step(std::numeric_limits<float>::quiet_NaN())
		.FixedRate(10.0f)
		.Samples(150)
		.Tail(10);
}>;

Rejected rejected;
