// expect: GainDb
#include <Utilities/Math/Filter/Biquad.h>


// A low-pass has no gain setting: GainDb is declared on the Peaking shape only.
auto rejected = BiquadDesign<float>().LowPass().CutoffHz(10.0).SampleHz(1000.0).GainDb(3.0).Coefficients();
