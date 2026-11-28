// expect: RealType
#include <Utilities/Math/Motion/RateLimiter.h>


// A rate limiter holds a real value: an integer type is refused by the builder's RealType constraint.
using Limit = Motion::RateLimiter<+[] {
	return Motion::RateLimiterBuilder<int>().Symmetric(2);
}>;


Limit limit;
