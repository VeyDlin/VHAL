// Smallest rate limiter, Cortex-M4: a symmetric slope with a builder period. The step takes the target only.
#include <Utilities/Math/Motion/RateLimiter.h>


using Limit = Motion::RateLimiter<+[] {
	return Motion::RateLimiterBuilder<float>().Symmetric(2.0f).Period(0.001f);
}>;


float SizeRun(float target, float dt) {
	Limit limit;
	limit.Reset(0.0f);
	limit.Step(target);
	static_cast<void>(dt);
	return limit.Get();
}
