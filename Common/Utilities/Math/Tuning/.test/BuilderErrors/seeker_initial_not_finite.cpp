// expect: ExtremumSeeker: the initial estimate must be finite
#include <Utilities/Math/Tuning/Extremum/Seeking.h>
#include <limits>


// An infinite start is not an estimate, so the configuration is refused.
using Rejected = Tuning::ExtremumSeeker<+[] {
	return Tuning::ExtremumSeekerBuilder<float>()
		.Dither(0.1f, 2.0f)
		.Gain(0.5f)
		.HighPass(0.2f)
		.Demodulation(0.5f)
		.Initial(std::numeric_limits<float>::infinity())
		.FixedRate(1000.0f);
}>;

Rejected rejected;
