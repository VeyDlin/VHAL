// expect: SampleSourceOf
#include <Utilities/Math/Fft/AdcSamples.h>
#include <Utilities/Math/Fft/RealFft.h>
#include <Utilities/Math/IQMath/IQMath.h>


// A float view cannot feed an IQ transform: the source must give the transform's Number exactly.
void Run(RealFft<256, iq24> &fft, AdcSamples<float, 12> &samples, iq24 (&amplitude)[129]) {
	fft.Analyze(samples, amplitude);
}
