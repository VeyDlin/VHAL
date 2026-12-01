// expect: StepFitter: Samples must be at least twice the dead-time count, so the dead times are whole samples
#include <Utilities/Math/Tuning/Model/StepFitter.h>


// Eight samples cannot place five dead-time cells as whole samples, so the record is refused below twice the dead-time count.
using Rejected = Tuning::StepFitter<+[] {
	return Tuning::StepFitterBuilder<float>()
		.FixedRate(1000.0f)
		.Samples(8)
		.Grid(4, 5);
}>;

Rejected rejected;
