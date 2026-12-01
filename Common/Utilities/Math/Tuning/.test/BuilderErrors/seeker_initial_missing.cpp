// expect: ExtremumSeeker: give an Initial
#include <Utilities/Math/Tuning/Extremum/Seeking.h>


// The estimate needs a start, so a configuration without Initial is refused.
using Rejected = Tuning::ExtremumSeeker<+[] {
	return Tuning::ExtremumSeekerBuilder<float>()
		.Dither(0.1f, 2.0f)
		.Gain(0.5f)
		.HighPass(0.2f)
		.Demodulation(0.5f)
		.FixedRate(1000.0f);
}>;

Rejected rejected;
