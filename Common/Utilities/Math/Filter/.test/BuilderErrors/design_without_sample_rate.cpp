// expect: SampleHzNotSet
#include <Utilities/Math/Filter/Biquad.h>


// The design has no sample rate. The constant design is computed when it is named in a constant expression, and the refusal names the
// missing setting.
constexpr BiquadDetail::Section<float, float> rejected = BiquadDesign<float>().LowPass().CutoffHz(10.0).Quality(0.7).ExactCoefficients();
