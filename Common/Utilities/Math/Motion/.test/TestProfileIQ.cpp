#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/Motion/SCurveProfile.h>
#include <Utilities/Math/Motion/TrapezoidalProfile.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <cmath>


// Host tests of the profiles in IQ<24> against the same profiles in float, for one move of D = 10 with velocity 2, acceleration 4 and
// jerk 20 (the trapezoid has no jerk). The tick is 0.001 s. The IQ tick is the nearest IQ<24> value of that tick, so every tick of the
// IQ clock differs from the float clock by at most half a raw value of IQ<24>, which is h = 2^-25 seconds.
//
// The bound, from analysis. Let k be the number of ticks so far. The two clocks differ by at most k (h + r), where r is the half ulp of
// the float clock: the float clock adds 0.001f to a value below 8 s, so its rounding is at most the half ulp of float in [4, 8), which
// is 2^-22 = 2.4e-7 per tick (r = 2^-22). A clock error of e seconds moves a profile by at most the largest velocity times e, which is
// 2 here. The term 64 * 2^-24 is the float reference's own evaluation error near positions of 10: the reference adds its positions in
// float eight times per evaluation (the origin and the seven segments of the walk), and a float sum of values in [8, 16) rounds by at
// most half an ulp, 2^-21, so the term is 8 * 2^-21 = 64 * 2^-24. The bound at tick k is
//   2 * k * (h + r) + 64 * 2^-24.
// The rounding of the IQ evaluation is not in this bound: its analysis is not finished, so the test does not claim a complete bound
// for the position. The test checks every tick against the bound above; a profile further off fails the test, and the bound is not
// widened to fit it.
//
// The planning times of IQ<24> are checked against the double closed form, with bounds that follow from the rounding of each planning
// operation, in the comments of CheckCurveCases and CheckCubeRootCase.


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
constexpr double bound64Raw = 64.0 / 16777216.0;    // 64 raw values of IQ<24>, 64 * 2^-24, the float reference's evaluation


// The value of an IQ<24> as a double: the raw value divided by 2^24, which is exact.
double ToDoubleExact(IQ<24> value) {
	return static_cast<double>(value.raw) / 16777216.0;
}


// An IQ<24> of a dyadic value, which is exact.
IQ<24> ExactIQ(double value) {
	return IQ<24>::FromFloat(static_cast<float>(value));
}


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


// The seven-segment times of IQ<24> against the double closed form, for four cases of the S-curve. The inputs are dyadic, so they are
// exact in IQ<24> and each error is the rounding of the planning. Let e = 2^-25 be half a raw value. An IQ product or quotient rounds by
// at most e, a sum or difference is exact, and the square root of IQSqrt.h is the integer Newton root of the scaled raw value, which is
// below one raw value (h = 2e) from the exact root.
//
// Full case (D = 10, v = 2, a = 4, j = 20): tJ = a / j has error d, |d| <= e. hold = v / a - tJ carries -d, and cruise = D / v - (hold +
// 2 tJ) carries -d + 2 d. Bound e.
//
// Velocity-limited (D = 10, v = 0.125, a = 4, j = 20): v / j = 0.00625 is inexact, error <= e; its root tJ has error at most
// e / (2 sqrt(0.00625)) + h = e (6.33 + 2) < 8.4 e. cruise = D / v - 2 tJ with D / v = 80 exact, error <= 16.7 e. Bound 17 e.
//
// No cruise, acceleration reached (D = 1, v = 2, a = 4, j = 20): tJ = 0.2 + d, |d| <= e. The square of tJ has error <= 1.4 e, the
// sum with 4D / a = 1 is exact, and the root S = 1.0198 has error <= h + 0.49 * 1.4 e < 2.7 e. peak = 2 D / (S + tJ) has error
// <= 1.34 * (2.7 e + e) + e < 6 e. hold = peak / a - tJ has error <= 6e / 4 + e + e = 3.5 e. Bound 4 e.
//
// The branch of each case is the one the comment names: the test checks fits, which is false when an intermediate is out of range.
void CheckCurveCases() {
	const double e = halfRawValue;

	// Full case.
	Motion::SCurveTimes<IQ<24>> full = Motion::PlanSCurve<IQ<24>>(ExactIQ(10.0), ExactIQ(2.0), ExactIQ(4.0), ExactIQ(20.0));
	Motion::SCurveTimes<double> fullClosed = Motion::PlanSCurve<double>(10.0, 2.0, 4.0, 20.0);
	VHAL_CHECK(full.fits);
	VHAL_CHECK(std::fabs(ToDoubleExact(full.jerkTime) - fullClosed.jerkTime) <= e);
	VHAL_CHECK(std::fabs(ToDoubleExact(full.holdTime) - fullClosed.holdTime) <= e);
	VHAL_CHECK(std::fabs(ToDoubleExact(full.cruiseTime) - fullClosed.cruiseTime) <= e);

	// Velocity-limited case.
	const double limitedBound = 17.0 * e;
	Motion::SCurveTimes<IQ<24>> limited = Motion::PlanSCurve<IQ<24>>(ExactIQ(10.0), ExactIQ(0.125), ExactIQ(4.0), ExactIQ(20.0));
	Motion::SCurveTimes<double> limitedClosed = Motion::PlanSCurve<double>(10.0, 0.125, 4.0, 20.0);
	VHAL_CHECK(limited.fits);
	VHAL_CHECK(std::fabs(ToDoubleExact(limited.jerkTime) - limitedClosed.jerkTime) <= limitedBound);
	VHAL_CHECK(std::fabs(ToDoubleExact(limited.cruiseTime) - limitedClosed.cruiseTime) <= limitedBound);
	VHAL_CHECK(limited.holdTime.raw == 0);

	// No cruise, acceleration reached.
	const double peakBound = 4.0 * e;
	Motion::SCurveTimes<IQ<24>> peaked = Motion::PlanSCurve<IQ<24>>(ExactIQ(1.0), ExactIQ(2.0), ExactIQ(4.0), ExactIQ(20.0));
	Motion::SCurveTimes<double> peakedClosed = Motion::PlanSCurve<double>(1.0, 2.0, 4.0, 20.0);
	VHAL_CHECK(peaked.fits);
	VHAL_CHECK(std::fabs(ToDoubleExact(peaked.jerkTime) - peakedClosed.jerkTime) <= peakBound);
	VHAL_CHECK(std::fabs(ToDoubleExact(peaked.holdTime) - peakedClosed.holdTime) <= peakBound);
	VHAL_CHECK(peaked.cruiseTime.raw == 0);
}


// The cube-root case (D = 2^-7, v = 2, a = 4, j = 20): the root x = D / (2 j) is the jerk time. x has error <= e, the cube root has the
// derivative 1 / (3 c^2) at the root c, and the Newton steps add at each step (4/3) e + e / (3 c) at most, of which the last one is left
// at the end (the earlier ones are damped by the quadratic convergence). So the bound is e (1 / (3 c^2) + 4/3 + 1 / (3 c)).
void CheckCubeRootCase() {
	const double e = halfRawValue;
	const double x = 0.0078125 / 40.0;
	const double c = std::cbrt(x);
	const double bound = e * (1.0 / (3.0 * c * c) + 4.0 / 3.0 + 1.0 / (3.0 * c));

	Motion::SCurveTimes<IQ<24>> root = Motion::PlanSCurve<IQ<24>>(ExactIQ(0.0078125), ExactIQ(2.0), ExactIQ(4.0), ExactIQ(20.0));
	VHAL_CHECK(root.fits);
	VHAL_CHECK(std::fabs(ToDoubleExact(root.jerkTime) - c) <= bound);
	VHAL_CHECK(root.holdTime.raw == 0);
	VHAL_CHECK(root.cruiseTime.raw == 0);
}


// The trapezoid in IQ<24> against the double closed form. The triangle (D = 0.5, v = 2, a = 4) has the peak sqrt(2), with error below
// h = 2e from the root, and the accelerate time peak / 4, with error e + 2e / 4 = 1.5 e; the bound is 2e. The cruise (D = 10) is exact.
void CheckTrapezoidTimes() {
	const double e = halfRawValue;

	Motion::TrapezoidTimes<IQ<24>> triangle = Motion::PlanTrapezoid<IQ<24>>(ExactIQ(0.5), ExactIQ(2.0), ExactIQ(4.0));
	Motion::TrapezoidTimes<double> triangleClosed = Motion::PlanTrapezoid<double>(0.5, 2.0, 4.0);
	VHAL_CHECK(triangle.fits);
	VHAL_CHECK(std::fabs(ToDoubleExact(triangle.peak) - triangleClosed.peak) <= 2.0 * e);
	VHAL_CHECK(std::fabs(ToDoubleExact(triangle.accelerateTime) - triangleClosed.accelerateTime) <= 2.0 * e);
	VHAL_CHECK(triangle.cruiseTime.raw == 0);

	Motion::TrapezoidTimes<IQ<24>> cruise = Motion::PlanTrapezoid<IQ<24>>(ExactIQ(10.0), ExactIQ(2.0), ExactIQ(4.0));
	VHAL_CHECK(cruise.fits);
	VHAL_CHECK(ToDoubleExact(cruise.accelerateTime) == 0.5);
	VHAL_CHECK(ToDoubleExact(cruise.cruiseTime) == 4.5);
	VHAL_CHECK(ToDoubleExact(cruise.peak) == 2.0);
}


// A run-time distance that is out of range of IQ<24> (its range is 128): the difference itself is refused. Then a distance in range
// whose intermediate D / v is out of range (a run-time velocity limit of 0.05): the plan is refused by the intermediate. Each refusal
// leaves the profile empty, done at its start.
void CheckRuntimeRefusal() {
	CurveIQ far;
	VHAL_CHECK(far.Plan(IQ<24>(0.0f), IQ<24>(200.0f)) == ResultStatus::outOfRange);
	VHAL_CHECK(far.Done());
	VHAL_CHECK(far.Position().raw == 0);

	CurveIQ slow;
	slow.SetVelocityLimit(IQ<24>::FromFloat(0.05f));
	VHAL_CHECK(slow.Plan(IQ<24>(0.0f), IQ<24>(10.0f)) == ResultStatus::outOfRange);
	VHAL_CHECK(slow.Done());
	VHAL_CHECK(slow.Position().raw == 0);

	CurveIQ ok;
	VHAL_CHECK(ok.Plan(IQ<24>(0.0f), IQ<24>(10.0f)) == ResultStatus::ok);
	VHAL_CHECK(!ok.Done());
}


}


int main() {
	CheckTrapezoidIQAgainstFloat();
	CheckCurveIQAgainstFloat();
	CheckTrapezoidIQLimits();
	CheckCurveCases();
	CheckCubeRootCase();
	CheckTrapezoidTimes();
	CheckRuntimeRefusal();

	return VhalCheck::Finish("Motion.TestProfileIQ");
}
