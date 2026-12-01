// expect: ExtremumSeeker: give a Gain
#include <Utilities/Math/Tuning/Extremum/Seeking.h>


// The integrator has no gain, so the estimate would never move, and the configuration is refused.
using Rejected = Tuning::ExtremumSeeker<+[] {
	return Tuning::ExtremumSeekerBuilder<float>()
		.Dither(0.1f, 2.0f)
		.HighPass(0.2f)
		.Demodulation(0.5f)
		.Initial(0.0f)
		.FixedRate(1000.0f);
}>;

Rejected rejected;
