// expect: the median needs an odd count
#include <Utilities/Math/Filter/MedianFilter.h>


// The median of an even count is the mean of two samples, which is another block; the count must be odd.
MedianFilter<float, 4> rejected;
