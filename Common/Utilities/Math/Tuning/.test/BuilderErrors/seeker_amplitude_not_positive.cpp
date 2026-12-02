// expect: ExtremumSeeker: the dither amplitude must be positive
#include <Utilities/Math/Tuning/Extremum/Seeking.h>


// A dither of no amplitude carries no gradient, so the configuration is refused.
using Rejected = Tuning::ExtremumSeeker<+[] {
	return Tuning::ExtremumSeekerBuilder<float>()
		.Dither(0.0f, 2.0f)
		.Gain(0.5f)
		.HighPass(0.2f)
		.Demodulation(0.5f)
		.Initial(0.0f)
		.FixedRate(1000.0f);
}>;

Rejected rejected;
