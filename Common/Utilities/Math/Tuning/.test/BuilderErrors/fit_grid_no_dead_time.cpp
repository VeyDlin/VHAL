// expect: StepFitter: the grid needs from one to 64 dead times
#include <Utilities/Math/Tuning/Model/StepFitter.h>


// A grid with no dead time has no cell for the delay, so the configuration is refused.
using Rejected = Tuning::StepFitter<+[] {
	return Tuning::StepFitterBuilder<float>()
		.FixedRate(1000)
		.Samples(200)
		.Grid(4, 0);
}>;

Rejected rejected;
