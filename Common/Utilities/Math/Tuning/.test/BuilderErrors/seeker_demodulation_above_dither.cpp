// expect: ExtremumSeeker: the demodulation corner must be below the dither frequency
#include <Utilities/Math/Tuning/Extremum/Seeking.h>


// A demodulation corner at the dither frequency passes the second harmonic of the product, so the configuration is refused.
using Rejected = Tuning::ExtremumSeeker<+[] {
	return Tuning::ExtremumSeekerBuilder<float>()
		.Dither(0.1f, 2.0f)
		.Gain(0.5f)
		.HighPass(0.2f)
		.Demodulation(2.0f)
		.Initial(0.0f)
		.FixedRate(1000.0f);
}>;

Rejected rejected;
