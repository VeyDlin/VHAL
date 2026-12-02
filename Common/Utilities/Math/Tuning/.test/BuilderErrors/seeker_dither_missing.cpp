// expect: ExtremumSeeker: give a Dither
#include <Utilities/Math/Tuning/Extremum/Seeking.h>


// A seeker with no dither has no probe to demodulate, so the configuration is refused.
using Rejected = Tuning::ExtremumSeeker<+[] {
	return Tuning::ExtremumSeekerBuilder<float>()
		.Gain(0.5f)
		.HighPass(0.2f)
		.Demodulation(0.5f)
		.Initial(0.0f)
		.FixedRate(1000.0f);
}>;

Rejected rejected;
