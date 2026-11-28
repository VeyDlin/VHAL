// Typical rate limiter, Cortex-M4: a symmetric slope with the period as an argument, and its setter.
#include <Utilities/Math/Motion/RateLimiter.h>


using Limit = Motion::RateLimiter<+[] {
	return Motion::RateLimiterBuilder<float>().Symmetric(2.0f);
}>;


float SizeRun(float target, float dt) {
	Limit limit;
	limit.Reset(0.0f);
	limit.SetSymmetric(3.0f);
	limit.Step(target, dt);
	return limit.Get();
}
