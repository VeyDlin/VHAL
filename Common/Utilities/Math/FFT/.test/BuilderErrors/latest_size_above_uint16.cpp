// expect: LatestSamples: Size must fit the ring's 16-bit capacity
#include <Utilities/Math/FFT/LatestSamples.h>


// The shared ring addresses its slots with a 16-bit index, so the window cannot be longer than its capacity.
LatestSamples<float, 65536> latest;
