// expect: CutoffHzOutOfRange
#include <Utilities/Math/Filter/Biquad.h>


// The design limit is a cut-off below a quarter of the sample rate; 300 Hz at 1000 Hz is refused in a constant expression.
constexpr BiquadDetail::Section<float, float> rejected = BiquadDesign<float>().LowPass().CutoffHz(300.0).SampleHz(1000.0).ExactCoefficients();
