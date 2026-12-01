// expect: ExtremumSeeker: give Demodulation once
#include <Utilities/Math/Tuning/Extremum/Seeking.h>


// A second Demodulation would replace the first, so the configuration is refused.
using Rejected = Tuning::ExtremumSeeker<+[] {
	return Tuning::ExtremumSeekerBuilder<float>()
		.Dither(0.1f, 2.0f)
		.Gain(0.5f)
		.HighPass(0.2f)
		.Demodulation(0.5f)
		.Demodulation(0.25f)
		.Initial(0.0f)
		.FixedRate(1000.0f);
}>;

Rejected rejected;
