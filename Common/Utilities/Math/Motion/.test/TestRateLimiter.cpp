#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/Motion/RateLimiter.h>
#include <VhalCheck.h>
#include <cmath>


// Host tests of the rate limiter: the step count to a target at the slope, the reach of a target inside one step, the largest step
// of every tick, the four configured forms (symmetric or asymmetric, with a builder period or a period argument), the setters, and
// the same limiter in IQ.


namespace {


using Symmetric = Motion::RateLimiter<+[] {
	return Motion::RateLimiterBuilder<float>().Symmetric(2.0f);
}>;

using Asymmetric = Motion::RateLimiter<+[] {
	return Motion::RateLimiterBuilder<float>().Rising(2.0f).Falling(4.0f);
}>;

using FixedAsymmetric = Motion::RateLimiter<+[] {
	return Motion::RateLimiterBuilder<float>().Period(0.1f).Falling(4.0f).Rising(2.0f);
}>;

using FixedSymmetric = Motion::RateLimiter<+[] {
	return Motion::RateLimiterBuilder<float>().Period(0.1f).Symmetric(2.0f);
}>;

using IQSymmetric = Motion::RateLimiter<+[] {
	return Motion::RateLimiterBuilder<IQ<16>>().Symmetric(IQ<16>(2.0f));
}>;


// Steps a dt-form limiter until the value reaches the target or the steps run out; returns the steps taken.
template<typename Limit>
int StepsToReach(Limit& limit, float target, float dt, int maxSteps) {
	for (int step = 1; step <= maxSteps; ++step) {
		limit.Step(target, dt);
		if (limit.Get() == target) {
			return step;
		}
	}
	return -1;
}


// A rising step of 1.0 at 2.0 per second and 0.1 s per step reaches the target in five steps, not four.
void CheckSymmetricRiseSteps() {
	Symmetric limit;
	limit.Reset(0.0f);

	int steps = StepsToReach(limit, 1.0f, 0.1f, 20);
	VHAL_CHECK_EQ(steps, 5);
}


// A falling step of 1.0 at 4.0 per second and 0.1 s per step reaches zero in three steps (0.4, 0.4, then the rest 0.2).
void CheckAsymmetricFallSteps() {
	Asymmetric limit;
	limit.Reset(1.0f);

	int steps = 0;
	for (int step = 1; step <= 10 && limit.Get() != 0.0f; ++step) {
		limit.Step(0.0f, 0.1f);
		steps = step;
	}
	VHAL_CHECK_EQ(steps, 3);
	VHAL_CHECK(limit.Get() == 0.0f);
}


// A rising move uses the rising slope and a falling move the falling slope: 0.2 up and 0.4 down per step at dt 0.1.
void CheckAsymmetricSlopesPerDirection() {
	Asymmetric limit;
	limit.Reset(0.0f);
	limit.Step(10.0f, 0.1f);
	VHAL_CHECK_NEAR(limit.Get(), 0.2f, 1e-6);

	limit.Reset(10.0f);
	limit.Step(0.0f, 0.1f);
	VHAL_CHECK_NEAR(limit.Get(), 9.6f, 1e-5);
}


// A target within one step is reached in that step, and a target at the value stays there.
void CheckInsideOneStep() {
	Symmetric limit;
	limit.Reset(0.0f);
	limit.Step(0.1f, 0.1f);
	VHAL_CHECK_NEAR(limit.Get(), 0.1f, 1e-6);

	limit.Step(0.1f, 0.1f);
	VHAL_CHECK_NEAR(limit.Get(), 0.1f, 1e-6);
}


// Over a run of targets that jump in both directions, no step is larger than the slope times the period, in either direction.
void CheckLargestStepNeverExceeded() {
	Asymmetric limit;
	limit.Reset(0.0f);

	const float targets[] = { 5.0f, -5.0f, 0.3f, 7.0f, -1.0f, 0.0f, 2.5f, -0.5f, 9.0f, -9.0f };
	const float dt = 0.05f;
	const float rise = 2.0f * dt;
	const float fall = 4.0f * dt;

	float previous = limit.Get();
	for (int tick = 0; tick < 400; ++tick) {
		limit.Step(targets[tick % 10], dt);
		float delta = limit.Get() - previous;
		bool withinRise = delta <= rise + 1e-6f;
		bool withinFall = -delta <= fall + 1e-6f;
		VHAL_CHECK(withinRise);
		VHAL_CHECK(withinFall);
		if (!withinRise || !withinFall) {
			return;
		}
		previous = limit.Get();
	}
}


// The builder's period form has no dt argument and steps by the builder's period.
void CheckFixedPeriodForm() {
	FixedAsymmetric limit;
	limit.Reset(0.0f);
	limit.Step(10.0f);
	VHAL_CHECK_NEAR(limit.Get(), 0.2f, 1e-6);

	FixedSymmetric symmetric;
	symmetric.Reset(0.0f);
	symmetric.Step(10.0f);
	VHAL_CHECK_NEAR(symmetric.Get(), 0.2f, 1e-6);
}


// The setters change the slope of the configured form: SetRising and SetFalling for the asymmetric, SetSymmetric for the symmetric.
void CheckSetters() {
	Asymmetric limit;
	limit.Reset(0.0f);
	limit.SetRising(1.0f);
	limit.Step(10.0f, 0.1f);
	VHAL_CHECK_NEAR(limit.Get(), 0.1f, 1e-6);

	Symmetric symmetric;
	symmetric.Reset(0.0f);
	symmetric.SetSymmetric(5.0f);
	symmetric.Step(10.0f, 0.1f);
	VHAL_CHECK_NEAR(symmetric.Get(), 0.5f, 1e-6);
}


// The same rise in IQ<16>: 2.0 per second at 0.125 s is 0.25, exact in IQ<16>, so the steps match the float ones.
void CheckIQRise() {
	IQSymmetric limit;
	limit.Reset(IQ<16>::FromFloat(0.0f));
	limit.Step(IQ<16>::FromFloat(1.0f), IQ<16>::FromFloat(0.125f));
	VHAL_CHECK(limit.Get() == IQ<16>::FromFloat(0.25f));

	for (int step = 0; step < 3; ++step) {
		limit.Step(IQ<16>::FromFloat(1.0f), IQ<16>::FromFloat(0.125f));
	}
	VHAL_CHECK(limit.Get() == IQ<16>::FromFloat(1.0f));
}


// A negative period counts as zero: the value does not move toward the target, in either direction, and a positive period after it
// still steps.
void CheckNegativePeriodIsZero() {
	Asymmetric limit;
	limit.Reset(1.0f);
	limit.Step(5.0f, -0.1f);
	VHAL_CHECK(limit.Get() == 1.0f);
	limit.Step(-5.0f, -0.1f);
	VHAL_CHECK(limit.Get() == 1.0f);

	limit.Step(5.0f, 0.1f);
	VHAL_CHECK_NEAR(limit.Get(), 1.2f, 1e-6);
}


}


int main() {
	CheckSymmetricRiseSteps();
	CheckAsymmetricFallSteps();
	CheckAsymmetricSlopesPerDirection();
	CheckInsideOneStep();
	CheckLargestStepNeverExceeded();
	CheckFixedPeriodForm();
	CheckSetters();
	CheckIQRise();
	CheckNegativePeriodIsZero();

	return VhalCheck::Finish("Motion.TestRateLimiter");
}
