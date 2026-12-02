// expect: StepTwoPoint: a filtered step needs the least-squares fit
#include <Utilities/Math/Tuning/Model/StepTwoPoint.h>


// The two-point method reads the lag of a filter as dead time, so a filtered record is refused and the least-squares fit is used.
using Rejected = Tuning::StepTwoPoint<+[] {
	return Tuning::StepTwoPointBuilder<float>()
		.Step(1.0f)
		.FixedRate(10.0f)
		.Samples(150)
		.Tail(10)
		.Filter(20.0f);
}>;

Rejected rejected;
