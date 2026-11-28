// expect: Symmetric cannot be combined with Rising or Falling
#include <Utilities/Math/Motion/RateLimiter.h>


// One form only: a symmetric slope and a rising slope are two configurations, and the limiter refuses both.
using Limit = Motion::RateLimiter<+[] {
	return Motion::RateLimiterBuilder<float>().Symmetric(2.0f).Rising(3.0f);
}>;


Limit limit;
