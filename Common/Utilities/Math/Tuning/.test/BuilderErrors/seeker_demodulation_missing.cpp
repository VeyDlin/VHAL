// expect: ExtremumSeeker: give a Demodulation
#include <Utilities/Math/Tuning/Extremum/Seeking.h>


// Without the demodulation low-pass the product is not averaged, so the configuration is refused.
using Rejected = Tuning::ExtremumSeeker<+[] {
	return Tuning::ExtremumSeekerBuilder<float>()
		.Dither(0.1f, 2.0f)
		.Gain(0.5f)
		.HighPass(0.2f)
		.Initial(0.0f)
		.FixedRate(1000.0f);
}>;

Rejected rejected;
