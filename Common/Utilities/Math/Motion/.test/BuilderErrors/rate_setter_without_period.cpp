// expect: period
#include <Utilities/Math/Motion/RateLimiter.h>


// The symmetric limiter has no Period() in its builder, so Step takes the period: a call with the target alone does not compile.
using Limit = Motion::RateLimiter<+[] {
	return Motion::RateLimiterBuilder<float>().Symmetric(2.0f);
}>;


void Use() {
	Limit limit;
	limit.Step(1.0f);
}
