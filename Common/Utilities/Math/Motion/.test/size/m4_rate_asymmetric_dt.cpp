// Largest rate limiter, Cortex-M4: a rising and a falling slope, the period as an argument, and both setters.
#include <Utilities/Math/Motion/RateLimiter.h>


using Limit = Motion::RateLimiter<+[] {
	return Motion::RateLimiterBuilder<float>().Rising(2.0f).Falling(4.0f);
}>;


float SizeRun(float target, float dt) {
	Limit limit;
	limit.Reset(0.0f);
	limit.SetRising(3.0f);
	limit.SetFalling(5.0f);
	limit.Step(target, dt);
	return limit.Get();
}
