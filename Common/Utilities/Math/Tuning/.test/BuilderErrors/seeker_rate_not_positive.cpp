// expect: ExtremumSeeker: the fixed rate must be positive
#include <Utilities/Math/Tuning/Extremum/Seeking.h>


// A rate of zero gives no tick period for the dither, so the configuration is refused.
using Rejected = Tuning::ExtremumSeeker<+[] {
	return Tuning::ExtremumSeekerBuilder<float>()
		.Dither(0.1f, 2.0f)
		.Gain(0.5f)
		.HighPass(0.2f)
		.Demodulation(0.5f)
		.Initial(0.0f)
		.FixedRate(0.0f);
}>;

Rejected rejected;
