#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/Motion/SCurveProfile.h>
#include <Utilities/Math/Motion/TrapezoidalProfile.h>
#include <VhalCheck.h>
#include <cmath>


// Host tests of the profiles in IQ<24> against the same profiles in float, for one move of D = 10 with velocity 2, acceleration 4 and
// jerk 20 (the trapezoid has no jerk). The tick is 0.001 s. The IQ tick is the nearest IQ<24> value of that tick, so every tick of the
// IQ clock differs from the float clock by at most half a raw value of IQ<24>, which is h = 2^-25 seconds.
//
// The bound, from analysis. Let k be the number of ticks so far. The two clocks differ by at most k (h + r), where r is
// the half ulp of the float clock: the float clock adds 0.001f to a value below 8 s, so its rounding is at most the half ulp of float
// in [4, 8), which is 2^-22 = 2.4e-7 per tick (r = 2^-22). A clock error of e seconds moves a profile by at most the largest velocity times e,
// which is 2 here. The rounding of the stored plan and of the evaluation adds at most 64 raw values, 64 * 2^-24. So the bound at tick k is
//   2 * k * (h + r) + 64 * 2^-24.
// The test checks every tick against that bound. A profile further off fails the test; the bound is not widened to fit it.


namespace {


using TrapezoidFloat = Motion::TrapezoidalProfile<+[] {
	return Motion::ProfileBuilder<float>().Velocity(2.0f).Acceleration(4.0f);
}>;

using TrapezoidIQ = Motion::TrapezoidalProfile<+[] {
	return Motion::ProfileBuilder<IQ<24>>().Velocity(IQ<24>(2.0f)).Acceleration(IQ<24>(4.0f));
}>;

using CurveFloat = Motion::SCurveProfile<+[] {
	return Motion::ProfileBuilder<float>().Velocity(2.0f).Acceleration(4.0f).Jerk(20.0f);
}>;

using CurveIQ = Motion::SCurveProfile<+[] {
	return Motion::ProfileBuilder<IQ<24>>().Velocity(IQ<24>(2.0f)).Acceleration(IQ<24>(4.0f)).Jerk(IQ<24>(20.0f));
}>;


constexpr double halfRawValue = 1.0 / 33554432.0;   // 2^-25, half of one raw value of IQ<24>
constexpr double floatHalfUlp = 1.0 / 4194304.0;     // 2^-22, the half ulp of float in [4, 8)
constexpr double bound64Raw = 64.0 / 16777216.0;    // 64 raw values of IQ<24>, 64 * 2^-24


// Runs the float profile and the IQ profile on the same move and checks the positions at every tick against the bound above.
template<typename FloatProfile, typename IQProfile>
void CheckAgainstFloat(FloatProfile& reference, IQProfile& fixed) {
	const float tickFloat = 0.001f;
	const IQ<24> tickIQ = IQ<24>::FromFloat(tickFloat);
	const int ticks = 6000;

	for (int tick = 1; tick <= ticks; ++tick) {
		reference.Step(tickFloat);
		fixed.Step(tickIQ);

		double difference = std::fabs(static_cast<double>(fixed.Position().ToFloat()) - static_cast<double>(reference.Position()));
		double bound = 2.0 * tick * (halfRawValue + floatHalfUlp) + bound64Raw;
		bool within = difference <= bound;
		VHAL_CHECK(within);
		if (!within) {
			return;
		}
	}

	VHAL_CHECK(reference.Done());
	VHAL_CHECK(fixed.Done());
}


void CheckTrapezoidIQAgainstFloat() {
	TrapezoidFloat reference;
	TrapezoidIQ fixed;
	reference.Plan(0.0f, 10.0f);
	fixed.Plan(IQ<24>(0.0f), IQ<24>(10.0f));

	CheckAgainstFloat(reference, fixed);
	VHAL_CHECK_NEAR(fixed.Position().ToFloat(), 10.0, 1e-4);
}


void CheckCurveIQAgainstFloat() {
	CurveFloat reference;
	CurveIQ fixed;
	reference.Plan(0.0f, 10.0f);
	fixed.Plan(IQ<24>(0.0f), IQ<24>(10.0f));

	CheckAgainstFloat(reference, fixed);
	VHAL_CHECK_NEAR(fixed.Position().ToFloat(), 10.0, 1e-4);
}


// The velocity of the IQ trapezoid never exceeds its limit by more than a few raw values, at every tick.
void CheckTrapezoidIQLimits() {
	TrapezoidIQ move;
	move.Plan(IQ<24>(0.0f), IQ<24>(10.0f));

	const IQ<24> tick = IQ<24>::FromFloat(0.001f);
	const IQ<24> limit = IQ<24>(2.0f);
	bool held = true;
	for (int step = 0; step < 6000; ++step) {
		move.Step(tick);
		IQ<24> velocity = move.Velocity();
		IQ<24> magnitude = velocity < IQ<24>(0.0f) ? IQ<24>(0.0f) - velocity : velocity;
		held = held && (magnitude.raw <= limit.raw + 4);
	}
	VHAL_CHECK(held);
}


}


int main() {
	CheckTrapezoidIQAgainstFloat();
	CheckCurveIQAgainstFloat();
	CheckTrapezoidIQLimits();

	return VhalCheck::Finish("Motion.TestProfileIQ");
}
