// expect: ExtremumSeeker: the dither frequency must be positive
#include <Utilities/Math/Tuning/Extremum/Seeking.h>


// A dither of zero frequency has no period in ticks, so the configuration is refused.
using Rejected = Tuning::ExtremumSeeker<+[] {
	return Tuning::ExtremumSeekerBuilder<float>()
		.Dither(0.1f, 0.0f)
		.Gain(0.5f)
		.HighPass(0.2f)
		.Demodulation(0.5f)
		.Initial(0.0f)
		.FixedRate(1000.0f);
}>;

Rejected rejected;
