// expect: ExtremumSeeker: the separation number Gain Amplitude Demodulation / (2 pi Frequency^2) must be below 0.04, so the loop is slow against the dither
#include <Utilities/Math/Tuning/Extremum/Seeking.h>


// With a dither of 0.1 at 2 Hz and a demodulation of 0.5 Hz, a gain of 25 per second gives Q = 25 * 0.1 * 0.5 / (2 pi * 4), about
// 0.050. The loop is then not slow against the dither, so the averaging does not hold and the configuration is refused.
using Rejected = Tuning::ExtremumSeeker<+[] {
	return Tuning::ExtremumSeekerBuilder<float>()
		.Dither(0.1f, 2.0f)
		.Gain(25.0f)
		.HighPass(0.2f)
		.Demodulation(0.5f)
		.Initial(0.0f)
		.FixedRate(1000.0f);
}>;

Rejected rejected;
