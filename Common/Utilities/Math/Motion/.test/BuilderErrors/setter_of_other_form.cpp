// expect: SetRising
#include <Utilities/Math/Motion/RateLimiter.h>


// A symmetric limiter declares SetSymmetric only: SetRising belongs to the asymmetric form.
using Limit = Motion::RateLimiter<+[] {
	return Motion::RateLimiterBuilder<float>().Symmetric(2.0f);
}>;


void Use() {
	Limit limit;
	limit.SetRising(3.0f);
}
