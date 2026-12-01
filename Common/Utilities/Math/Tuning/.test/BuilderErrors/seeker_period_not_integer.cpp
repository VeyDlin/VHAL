// expect: ExtremumSeeker: the dither period must be an integer number of ticks, at least 4
#include <Utilities/Math/Tuning/Extremum/Seeking.h>


// A dither of 3 Hz at a rate of 1 kHz has 333.3 ticks per cycle, so the recurrence can not restart on the same tick, and the
// configuration is refused.
using Rejected = Tuning::ExtremumSeeker<+[] {
	return Tuning::ExtremumSeekerBuilder<float>()
		.Dither(0.1f, 3.0f)
		.Gain(0.5f)
		.HighPass(0.2f)
		.Demodulation(0.5f)
		.Initial(0.0f)
		.FixedRate(1000.0f);
}>;

Rejected rejected;
