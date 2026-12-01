// expect: StepTwoPoint: give a Tail
#include <Utilities/Math/Tuning/Model/StepTwoPoint.h>


// The two points are read at the start and at the end of the record, so a configuration without a tail is refused.
using Rejected = Tuning::StepTwoPoint<+[] {
	return Tuning::StepTwoPointBuilder<float>()
		.Step(2.0f)
		.FixedRate(10.0f)
		.Samples(200);
}>;

Rejected rejected;
