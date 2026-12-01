// expect: ExtremumSeeker: Limits needs Min < Max
#include <Utilities/Math/Tuning/Extremum/Seeking.h>


// Limits with the minimum above the maximum hold no searched value, so the configuration is refused.
using Rejected = Tuning::ExtremumSeeker<+[] {
	return Tuning::ExtremumSeekerBuilder<float>()
		.Dither(0.1f, 2.0f)
		.Gain(0.5f)
		.HighPass(0.2f)
		.Demodulation(0.5f)
		.Initial(0.0f)
		.FixedRate(1000.0f)
		.Limits(1.0f, -1.0f);
}>;

Rejected rejected;
