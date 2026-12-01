// expect: HillClimber: AdaptiveStep needs Grow times Shrink below one, so the step settles at the peak
#include <Utilities/Math/Tuning/Extremum/HillClimb.h>


// Each improvement and reversal pair would grow the step on net, so the step would not settle at the peak: the configuration is refused.
using Rejected = Tuning::HillClimber<+[] {
	return Tuning::HillClimberBuilder<float>()
		.Start(0.2f)
		.Step(0.05f)
		.AdaptiveStep(1.5f, 0.8f, 0.01f, 0.2f);
}>;

Rejected rejected;
