// expect: ExtremumSeeker: the high-pass corner must be below the dither frequency
#include <Utilities/Math/Tuning/Extremum/Seeking.h>


// A washout above the dither frequency removes the dither itself, so the gradient is lost and the configuration is refused.
using Rejected = Tuning::ExtremumSeeker<+[] {
	return Tuning::ExtremumSeekerBuilder<float>()
		.Dither(0.1f, 2.0f)
		.Gain(0.5f)
		.HighPass(3.0f)
		.Demodulation(0.5f)
		.Initial(0.0f)
		.FixedRate(1000.0f);
}>;

Rejected rejected;
