// expect: RealType
#include <Utilities/Math/Filter/Biquad.h>


// A biquad needs a real type: an integer has no range for the sums of products.
Biquad<int> rejected;
