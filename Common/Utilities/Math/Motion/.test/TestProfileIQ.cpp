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
// The bound, from analysis. Let e = 2^-25 (half a raw value of IQ<24>, the rounding of one IQ product or quotient) and let k be the
// number of ticks so far. The bound at tick k is
//   2 k (h + r) + T_plan + T_IQ + T_float,
// with the four terms derived below. Units of e are used for the last three.
//
// The clock. The two clocks differ by at most k (h + r): the IQ tick is off by h = 2^-25 per tick, and the float clock adds 0.001f to a
// value below 8 s, so its rounding is at most the half ulp of float in [4, 8), r = 2^-22 per tick. A clock error moves a profile by at
// most the largest velocity (2) times the clock error.
//
// T_plan, the planning times. The phase times of the IQ plan differ from those of the float plan (the move of this test is the full
// case of the planning tests). Per phase, the IQ time is within e of its closed form (the planning test). The float time is within
//   jerk tJ = a / j: fl(0.2) has error 2^-27 = e/4;
//   hold tA = v/a - tJ: fl(0.2) gives e/4, the subtraction rounds at ulp 2^-25 (half 2e): 2.25 e;
//   cruise tV = D/v - (tA + 2 tJ): the sum 0.7 carries 2.25e + e/2 and its rounding (half ulp 2^-24 = e): 3.75 e; then 5 - 0.7 = 4.3
//     rounds at the half ulp of [4, 8), 2^-22 = 8e: 11.75 e in all.
// So the phase times differ by at most 1.25 e (jerk), 3.25 e (hold) and 12.75 e (cruise). The shifts of the boundaries after m segments
// are the sums of the segment differences: 1.25, 4.5, 5.75, 18.5, 19.75, 23.0 and 24.25 e for m = 1..7, which total 97.0 e. A shift of
// a boundary moves the position by at most the largest velocity (2) times the shift, so T_plan = 2 * 97.0 e = 194 e.
//
// T_IQ, the IQ evaluation of the walk (Evaluate, SCurveAt, AdvanceConstantJerk). One advance on a segment of duration d with jerk J
// has these roundings: squared = d d (e); position v d, a squared, the halving of it, J squared, times d, the sixth (six roundings);
// velocity a d, J squared and its halving (three); acceleration J d (one). Sums are exact. The errors (P, V, A) after an advance
// follow from
//   P' = P + d V + (d^2 / 2) A + Lp,   V' = V + d A + Lv,   A' = A + La,
// where the rounding of squared also reaches the velocity with sensitivity J / 2 (10 in a jerk segment) and the position with
// sensitivity a / 2 + J d / 6. In a jerk segment (d = 0.2, |J| = 20, |a| <= 4): Lp = 6.4 e, Lv = 12.5 e, La = e. In a hold (d = 0.3,
// J = 0, a = 4): Lp = 4.5 e, Lv = e, La = 0. In the cruise (d = 4.3, J = 0, a = 0): Lp = e, Lv = 0, La = 0. Starting from rest, the
// seven segments (jerk, hold, jerk, cruise, jerk, hold, jerk) give P = 206.1 e after the walk; the partial last segment is bounded by
// the full one, since the errors grow with the duration. So T_IQ = 207 e.
//
// T_float, the float reference evaluated the same way. Its roundings are those of float: a sum of positions in [8, 16) rounds at half
// an ulp 2^-21 = 16 e, the velocities (up to 2 and 4) at 2 e to 4 e, the accelerations (up to 4) at 4 e to 8 e, and the products
// near zero at their own small half ulps. Per advance the position takes 56 e (three additions at 16 e and the products), the velocity
// 10 e and the acceleration 8 e (jerk segments only). The same recursion gives P = 778 e after the walk, so T_float = 778 e. The
// earlier term 64 * 2^-24 = 128 e counted only the position additions and is replaced by this.
//
// The total of the three planning and evaluation terms is 194 + 207 + 778 = 1179 e, which is 1179 * 2^-25.
//
// The trapezoid has no jerk and no walk: its phase times are exact in both types (0.5, 4.5 and 2), so T_plan is 0. Its position is a
// closed form of the phase at the clock, with about five IQ roundings in the evaluation (T_IQ = 5 e). The float evaluation adds two
// sums of positions up to 10 at half an ulp 16 e, and the products at small half ulps (about 4 e), so T_float = 36 e and the trapezoid
// walk term is 41 e.
//
// The test checks every tick against the bound; a profile further off fails the test, and the bound is not widened to fit it.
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
// The walk terms of the bound (see the comment at the top): the S-curve plan's planning difference, its IQ evaluation and the float
// reference's evaluation, and the trapezoid's IQ and float evaluations.
constexpr double curvePlanningTerm = 194.0 * halfRawValue;
constexpr double curveIQTerm = 207.0 * halfRawValue;
constexpr double curveFloatTerm = 778.0 * halfRawValue;
constexpr double curveWalkBound = curvePlanningTerm + curveIQTerm + curveFloatTerm;
constexpr double trapezoidWalkBound = (5.0 + 36.0) * halfRawValue;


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
void CheckAgainstFloat(FloatProfile& reference, IQProfile& fixed, double walkBound) {
	const float tickFloat = 0.001f;
	const IQ<24> tickIQ = IQ<24>::FromFloat(tickFloat);
	const int ticks = 6000;

	for (int tick = 1; tick <= ticks; ++tick) {
		reference.Step(tickFloat);
		fixed.Step(tickIQ);

		double difference = std::fabs(static_cast<double>(fixed.Position().ToFloat()) - static_cast<double>(reference.Position()));
		double bound = 2.0 * tick * (halfRawValue + floatHalfUlp) + walkBound;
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

	CheckAgainstFloat(reference, fixed, trapezoidWalkBound);
	VHAL_CHECK_NEAR(fixed.Position().ToFloat(), 10.0, 1e-4);
}


void CheckCurveIQAgainstFloat() {
	CurveFloat reference;
	CurveIQ fixed;
	reference.Plan(0.0f, 10.0f);
	fixed.Plan(IQ<24>(0.0f), IQ<24>(10.0f));

	CheckAgainstFloat(reference, fixed, curveWalkBound);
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
