#include <VHAL.h>
#include <Utilities/Math/Tuning/Extremum/HillClimb.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <cmath>
#include <limits>


// Host tests of the perturb-and-observe climber. The objective is f(x) = -(x - 0.3)^2, so the peak is at 0.3. The climber starts at 0.9
// (distance D0 = 0.6) and moves one candidate per call: an improvement moves it onto the candidate and keeps the direction, a reversal
// keeps it in place and flips the direction. The first call measures the start.
//
// Bounds, derived before the run.
//
// Fixed step s, exact arithmetic. Let D be the distance to the peak. Moving toward the peak to a candidate at distance |D - s| is an
// improvement iff |D - s| < D iff D > s/2. Moving away is always a reversal (the distance grows by s). Each accepted move toward the peak
// lowers D by s when D >= s, and when s/2 < D < s it leaves D' = s - D < s/2. A climber with D <= s/2 rejects both candidates, so it
// stays put. Hence the final distance is at most s/2, and the number of accepted moves is at most floor(D0/s) + 1 = 13 for s = 0.05.
// The float bound (the drift from rounding): a position x + d s rounds by at most 2^-24 * 1.2 = 7.2e-8. A comparison of two objective
// values decides wrongly only when their difference, s (2D - s), is below the rounding of the values, 2 * 2^-24 * 0.36 = 4.3e-8, so
// |D - s/2| <= 4.3e-8 / (2 s) = 4.3e-7. One decision drifts the distance by at most 4.3e-7 + 7.2e-8 = 5e-7, over at most 14
// decisions that is 7e-6, so the float bound is 0.025 + 1e-5. The double rounding is 2^-53, so the drift is 1.4e-14 and the bound is
// 0.025 + 1e-13.
//
// Adaptive step with Grow = 1.2, Shrink = 0.5, MinStep = 0.01, MaxStep = 0.2 (so Grow * Shrink = 0.6 < 1). Let s be the step. Three kinds
// of call exist:
//   (a) toward, with D >= s: the distance falls by s >= MinStep and the step grows. At most D0 / MinStep = 60 such calls.
//   (b) toward, with s/2 < D < s: the distance becomes s - D < s/2, the step grows and the next reversal shrinks it, so the step seen
//       by the next toward call is at most 0.6 s, unless it is clamped at MinStep.
//   (c) toward, with D <= s/2: a reversal, then the away candidate is a reversal too, so the step shrinks twice (factor 0.25).
// Each (b) or (c) event lowers log(step) by at least log(1/0.6) = 0.51, or by log 2 = 0.69 for a single reversal. The steps grow by
// log 1.2 = 0.18 per (a) call, at most 60 times, that is 10.9 in total, and the step lies between 0.01 and 0.2 (log range 3.0). So there are
// at most (3.0 + 10.9) / 0.51 = 27 events of (b) and (c) in total, each of at most three calls. Once the distance is at most MinStep/2 =
// 0.005 the climber stays (the case (c) with the clamp), and the step falls to MinStep within log2(0.2 / 0.01) = 4.3 reversals. So the
// climber is settled within 60 + 3 * 27 = 141 calls, and the test runs 300 calls. At the settled state the distance is at most
// MinStep/2 = 0.005, and the bound is 0.005 + 1e-13 (the double drift, as above, with at most 300 moves of 1e-16 rounding).
//
// The growth and the shrink are exact: after an improvement from 0.2 with step 0.05, the step is 0.06 (Grow, 1.2 * 0.05), and a reversal
// from 0.4 gives a step 0.025 (Shrink, 0.5 * 0.05). These are the values of the checks, derived here and not fitted.


namespace {


template<std::floating_point RealType>
RealType Peak(RealType x) {
	const RealType offset = x - RealType(0.3);
	return -offset * offset;
}


template<typename Climber, std::floating_point RealType>
void Drive(Climber& climber, uint32 calls) {
	for (uint32 index = 0; index < calls; index = index + 1) {
		const RealType probe = climber.Request();
		climber.Report(Peak<RealType>(probe));
	}
}


// The fixed step in single precision: the distance is at most half the step, plus the float drift.
void CheckFixedFloat() {
	using Fixed = Tuning::HillClimber<+[] {
		return Tuning::HillClimberBuilder<float>()
			.Start(0.9f)
			.Step(0.05f);
	}>;

	Fixed climber;
	float previous = -std::numeric_limits<float>::infinity();
	for (uint32 index = 0; index < 100; index = index + 1) {
		const float probe = climber.Request();
		climber.Report(Peak<float>(probe));
		VHAL_CHECK(climber.Value() >= previous);
		previous = climber.Value();
	}
	VHAL_CHECK(std::fabs(static_cast<double>(climber.Position()) - 0.3) <= 0.025 + 1e-5);
}


// The fixed step in double precision.
void CheckFixedDouble() {
	using Fixed = Tuning::HillClimber<+[] {
		return Tuning::HillClimberBuilder<double>()
			.Start(0.9)
			.Step(0.05);
	}>;

	Fixed climber;
	Drive<Fixed, double>(climber, 100);
	VHAL_CHECK(std::fabs(climber.Position() - 0.3) <= 0.025 + 1e-13);
	VHAL_CHECK(climber.StepSize() == 0.05);
}


// The adaptive step: the climber settles within MinStep / 2 of the peak, and the step falls to MinStep (derived in the header comment).
void CheckAdaptiveSettles() {
	using Adaptive = Tuning::HillClimber<+[] {
		return Tuning::HillClimberBuilder<double>()
			.Start(0.9)
			.Step(0.05)
			.AdaptiveStep(1.2, 0.5, 0.01, 0.2);
	}>;

	Adaptive climber;
	Drive<Adaptive, double>(climber, 300);
	VHAL_CHECK(std::fabs(climber.Position() - 0.3) <= 0.005 + 1e-13);
	VHAL_CHECK(climber.StepSize() == 0.01);
}


// An improvement grows the step by Grow, from 0.05 to 0.06 (the start is at 0.2, the candidate 0.25 is nearer the peak).
void CheckGrowthOnImprovement() {
	using Adaptive = Tuning::HillClimber<+[] {
		return Tuning::HillClimberBuilder<double>()
			.Start(0.2)
			.Step(0.05)
			.AdaptiveStep(1.2, 0.5, 0.01, 0.2);
	}>;

	Adaptive climber;
	Drive<Adaptive, double>(climber, 1);
	VHAL_CHECK(climber.Position() == 0.2);
	Drive<Adaptive, double>(climber, 1);
	VHAL_CHECK(climber.Position() == 0.25);
	VHAL_CHECK(std::fabs(climber.StepSize() - 0.06) <= 1e-15);
}


// A reversal shrinks the step by Shrink and keeps the point, then the reversed candidate is an improvement (from 0.4 the forward candidate
// 0.45 is worse, the backward candidate 0.375 is nearer the peak).
void CheckShrinkOnReversal() {
	using Adaptive = Tuning::HillClimber<+[] {
		return Tuning::HillClimberBuilder<double>()
			.Start(0.4)
			.Step(0.05)
			.AdaptiveStep(1.2, 0.5, 0.01, 0.2);
	}>;

	Adaptive climber;
	Drive<Adaptive, double>(climber, 1);
	Drive<Adaptive, double>(climber, 1);
	VHAL_CHECK(climber.Position() == 0.4);
	VHAL_CHECK(std::fabs(climber.StepSize() - 0.025) <= 1e-15);
	Drive<Adaptive, double>(climber, 1);
	VHAL_CHECK(climber.Position() == 0.375);
}


void CheckProtocol() {
	using Fixed = Tuning::HillClimber<+[] {
		return Tuning::HillClimberBuilder<float>()
			.Start(0.9f)
			.Step(0.05f);
	}>;

	Fixed climber;
	VHAL_CHECK(climber.Report(0.0f) == ResultStatus::invalidParameter);
	VHAL_CHECK(climber.Position() == 0.9f);
	VHAL_CHECK(climber.Value() == 0.0f);

	const float start = climber.Request();
	VHAL_CHECK(start == 0.9f);
	VHAL_CHECK(climber.Request() == start);

	const float nan = std::numeric_limits<float>::quiet_NaN();
	const float infinity = std::numeric_limits<float>::infinity();
	VHAL_CHECK(climber.Report(nan) == ResultStatus::invalidParameter);
	VHAL_CHECK(climber.Report(infinity) == ResultStatus::invalidParameter);
	VHAL_CHECK(climber.Request() == start);
	VHAL_CHECK(climber.Report(Peak<float>(start)) == ResultStatus::ok);
	VHAL_CHECK(climber.Report(Peak<float>(start)) == ResultStatus::invalidParameter);

	const float candidate = climber.Request();
	VHAL_CHECK(candidate != start);
	VHAL_CHECK(climber.Report(Peak<float>(candidate)) == ResultStatus::ok);
}


}


int main() {
	CheckFixedFloat();
	CheckFixedDouble();
	CheckAdaptiveSettles();
	CheckGrowthOnImprovement();
	CheckShrinkOnReversal();
	CheckProtocol();
	return VhalCheck::Finish("TestHillClimber");
}
