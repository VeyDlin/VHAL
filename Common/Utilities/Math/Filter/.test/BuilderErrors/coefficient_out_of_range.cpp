// expect: does not fit its coefficient type
#include <Utilities/Math/Filter/Biquad.h>


// A peak of 20 dB at 200 Hz with Q = 0.25 has the numerator term 2 (K / Q) A n = 7.51 (K = tan(pi 0.2), A = 10^(20/40)), above the 6.4
// that an IQ<27> coefficient may take (CoefficientRawLimit). The constant design is refused, and the diagnostic names the shape and the value.
using Rejected = FixedBiquad<+[] {
	return BiquadDesign<IQ<24>, IQ<27>>().Peaking().CutoffHz(200.0).SampleHz(1000.0).Quality(0.25).GainDb(20.0);
}>;
Rejected rejected;
