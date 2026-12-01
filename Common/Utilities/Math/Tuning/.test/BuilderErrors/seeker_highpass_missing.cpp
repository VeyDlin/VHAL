// expect: ExtremumSeeker: give a HighPass
#include <Utilities/Math/Tuning/Extremum/Seeking.h>


// Without the washout the objective's level passes into the product, so the configuration is refused.
using Rejected = Tuning::ExtremumSeeker<+[] {
	return Tuning::ExtremumSeekerBuilder<float>()
		.Dither(0.1f, 2.0f)
		.Gain(0.5f)
		.Demodulation(0.5f)
		.Initial(0.0f)
		.FixedRate(1000.0f);
}>;

Rejected rejected;
