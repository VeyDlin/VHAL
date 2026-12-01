// expect: ExtremumSeeker: give FixedRate once
#include <Utilities/Math/Tuning/Extremum/Seeking.h>


// Two tick rates would leave the gain's unit and the dither's period open, so the second call is refused.
using Rejected = Tuning::ExtremumSeeker<+[] {
	return Tuning::ExtremumSeekerBuilder<float>()
		.Dither(0.1f, 2.0f)
		.Gain(0.5f)
		.HighPass(0.2f)
		.Demodulation(0.5f)
		.Initial(0.0f)
		.FixedRate(1000.0f)
		.FixedRate(500.0f);
}>;

Rejected rejected;
