// IQ rate limiter, Cortex-M0+: a symmetric slope in IQ<16> with the period as an argument. The inputs are raw values, so the table holds
// the limiter and not the conversion of a float.
#include <Utilities/DataTypes.h>
#include <Utilities/Math/Motion/RateLimiter.h>


using Limit = Motion::RateLimiter<+[] {
	return Motion::RateLimiterBuilder<IQ<16>>().Symmetric(IQ<16>(2.0f));
}>;


int32 SizeRunRaw(int32 targetRaw, int32 dtRaw) {
	Limit limit;
	limit.Reset(IQ<16>::FromRaw(0));
	limit.Step(IQ<16>::FromRaw(targetRaw), IQ<16>::FromRaw(dtRaw));
	return limit.Get().raw;
}
