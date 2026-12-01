// expect: StepTwoPoint: Tail must be from one sample to half of Samples
#include <Utilities/Math/Tuning/Model/StepTwoPoint.h>


// A tail longer than half the record would take the final value from the rising part of the response, so the configuration is refused.
using Rejected = Tuning::StepTwoPoint<+[] {
	return Tuning::StepTwoPointBuilder<float>()
		.Step(1.0f)
		.FixedRate(10.0f)
		.Samples(150)
		.Tail(80);
}>;

Rejected rejected;
