// expect: ExtremumSeeker: the gain must be positive
#include <Utilities/Math/Tuning/Extremum/Seeking.h>


// A negative gain climbs away from the peak: the integrator is the ascent law theta += k z, so the configuration is refused.
using Rejected = Tuning::ExtremumSeeker<+[] {
	return Tuning::ExtremumSeekerBuilder<float>()
		.Dither(0.1f, 2.0f)
		.Gain(-0.5f)
		.HighPass(0.2f)
		.Demodulation(0.5f)
		.Initial(0.0f)
		.FixedRate(1000.0f);
}>;

Rejected rejected;
