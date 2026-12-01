// expect: ExtremumSeeker: give a FixedRate
#include <Utilities/Math/Tuning/Extremum/Seeking.h>


// Without the fixed rate the dither has no period in ticks, so the configuration is refused.
using Rejected = Tuning::ExtremumSeeker<+[] {
	return Tuning::ExtremumSeekerBuilder<float>()
		.Dither(0.1f, 2.0f)
		.Gain(0.5f)
		.HighPass(0.2f)
		.Demodulation(0.5f)
		.Initial(0.0f);
}>;

Rejected rejected;
