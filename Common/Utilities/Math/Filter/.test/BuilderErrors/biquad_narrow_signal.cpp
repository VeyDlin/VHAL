// expect: RangeAtLeast
#include <Utilities/Math/Filter/Biquad.h>


// IQ<27> holds magnitudes up to 16, below the 20 that the partial sums of the direct form need.
Biquad<IQ<27>> rejected;
