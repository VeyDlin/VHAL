// expect: a time-proportional window needs at least one tick
#include <Utilities/Math/Signal/TimeProportional.h>


// A window with no tick is refused.
TimeProportional<float, 0> rejected;
