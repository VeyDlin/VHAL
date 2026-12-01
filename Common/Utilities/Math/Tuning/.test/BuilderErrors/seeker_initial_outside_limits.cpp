// expect: ExtremumSeeker: the initial estimate must lie between the limits
#include <Utilities/Math/Tuning/Extremum/Seeking.h>


// The estimate starts outside its limits, which would clamp it on the first step, so the configuration is refused.
using Rejected = Tuning::ExtremumSeeker<+[] {
	return Tuning::ExtremumSeekerBuilder<float>()
		.Dither(0.1f, 2.0f)
		.Gain(0.5f)
		.HighPass(0.2f)
		.Demodulation(0.5f)
		.Initial(3.0f)
		.FixedRate(1000.0f)
		.Limits(-1.0f, 1.0f);
}>;

Rejected rejected;
