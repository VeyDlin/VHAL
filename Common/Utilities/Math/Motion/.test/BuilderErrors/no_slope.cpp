// expect: give Symmetric, or both Rising and Falling
#include <Utilities/Math/Motion/RateLimiter.h>


// A period alone gives no slope: the limiter needs Symmetric, or both Rising and Falling.
using Limit = Motion::RateLimiter<+[] {
	return Motion::RateLimiterBuilder<float>().Period(0.1f);
}>;


Limit limit;
