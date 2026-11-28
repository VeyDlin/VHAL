// expect: whole cycles need an even count of half-cycles
#include <Utilities/Math/Signal/BurstFiring.h>


// An odd count of half-cycles would end a burst on the other polarity; 41 is refused.
BurstFiring<float, 41> rejected;
