// expect: StepFitter: Samples must be from 8 to 4096
#include <Utilities/Math/Tuning/Model/StepFitter.h>


// Four samples cannot give a fit with a dead time and a time constant, so the record is refused below eight samples.
using Rejected = Tuning::StepFitter<+[] {
	return Tuning::StepFitterBuilder<float>()
		.Samples(4)
		.Grid(4, 2);
}>;

Rejected rejected;
