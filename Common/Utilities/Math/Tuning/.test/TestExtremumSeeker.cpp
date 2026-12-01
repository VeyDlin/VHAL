#include <VHAL.h>
#include <Utilities/Math/Filter/LowPassFilter.h>
#include <Utilities/Math/Tuning/Extremum/Seeking.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <cmath>
#include <limits>


// Host tests of the extremum seeker: a sinusoidal dither of amplitude a at frequency f, a washout, a demodulation low-pass and an
// integrator theta += k h z, with h = 1 / rate and z the demodulated gradient. The gain k is per second, like every rate-based
// parameter. The objective is maximised.
//
// Averaged model, derived. Let J have curvature J'' = -H < 0 near the peak theta*. The washed and demodulated product averages to
// z = (a G / 2) J'(theta), where G = (w tau)^2 / (1 + (w tau)^2) lies in (0, 1), tau = 1 / (2 pi washout), w = 2 pi f.
//
// Time constant, derived. The averaged error obeys s^2 + w_d s + w_d k a G H / 2 = 0 with w_d = 2 pi demodulation. For w_d much
// larger than k a G H / 2 the slow root is -k a G H / 2, so the averaged time constant is 1 / (k a G H / 2). The owner's smallest
// configuration with H = 2 (the test's objective) gives 20 s. The run lasts ten time constants.
//
// Jury bound of the sampled averaged system, derived. With p = T / (T + 1), T = rate / (2 pi demodulation) and the sampled gain
// g = (k / rate) (a G H / 2) (1 - p), the characteristic polynomial is x^2 - (1 + p - g) x + p. Jury's conditions are g > 0 and
// g < 2 (1 + p), so 0 < k a G H / (2 rate) < 2 (1 + p) / (1 - p) = 4 T + 2.
//
// Separation rule, required, not derived. The averaging needs the loop slow against the dither. The builder refuses
// Q = k a demodulation / (2 pi f^2) >= 0.04, which is the continuous separation number k a w_d / w^2. The measured edge of the
// averaging lies between 0.06 and 0.10, so 0.04 keeps a margin. With k a = 0.05, rate 1000 Hz and demodulation 0.5 Hz, T = 318.3 and
// 4 T + 2 = 1275.2, so the Jury bound needs G H below 2 rate (4 T + 2) / (k a) = 5.1e7. The test's G H is about 2, so the separation rule
// binds first.
//
// Requirement, not derived. After the run the estimate lies within the dither amplitude a of the peak. The averaging theory gives a
// neighbourhood of order a with constants this track does not derive, so the tolerance is a requirement and not a result.


namespace {


// The owner's smallest configuration, in single precision, with the peak at 0.6 and the start at 0. Its Q is 0.001.
using Seeker = Tuning::ExtremumSeeker<+[] {
	return Tuning::ExtremumSeekerBuilder<float>()
		.Dither(0.1f, 2.0f)
		.Gain(0.5f)
		.HighPass(0.2f)
		.Demodulation(0.5f)
		.Initial(0.0f)
		.FixedRate(1000.0f);
}>;

// The same, started above the peak.
using SeekerFromAbove = Tuning::ExtremumSeeker<+[] {
	return Tuning::ExtremumSeekerBuilder<float>()
		.Dither(0.1f, 2.0f)
		.Gain(0.5f)
		.HighPass(0.2f)
		.Demodulation(0.5f)
		.Initial(1.2f)
		.FixedRate(1000.0f);
}>;

// The smallest configuration with a limit that holds the estimate below the peak, which lies outside the limits.
using LimitedSeeker = Tuning::ExtremumSeeker<+[] {
	return Tuning::ExtremumSeekerBuilder<float>()
		.Dither(0.1f, 2.0f)
		.Gain(0.5f)
		.HighPass(0.2f)
		.Demodulation(0.5f)
		.Initial(0.0f)
		.FixedRate(1000.0f)
		.Limits(-1.0f, 1.0f);
}>;

// The same configuration in double precision.
using SeekerDouble = Tuning::ExtremumSeeker<+[] {
	return Tuning::ExtremumSeekerBuilder<double>()
		.Dither(0.1, 2.0)
		.Gain(0.5)
		.HighPass(0.2)
		.Demodulation(0.5)
		.Initial(0.0)
		.FixedRate(1000.0);
}>;


// The peak of the objective J = 1 - (theta - peak)^2, so H = 2 and the averaged time constant is 20 s at the owner's gain.
constexpr float peak = 0.6f;
// The requirement's tolerance: one dither amplitude a, the O(a) neighbourhood (a requirement, not derived).
constexpr float tolerance = 0.1f;
// Ten averaged time constants at 1 kHz: 200 s, so the initial error is reduced by about e^10.
constexpr uint32 runTicks = 200000;


// The distance of the estimate from the peak after the run, with the objective measured at each probe.
template<typename SeekerType>
float DistanceAfterRun(SeekerType& seeker, uint32 ticks) {
	for (uint32 tick = 0; tick < ticks; tick = tick + 1) {
		const float probe = seeker.Input();
		const float measured = 1.0f - (probe - peak) * (probe - peak);
		seeker.Update(measured);
	}
	return std::fabs(seeker.Estimate() - peak);
}


void CheckConvergesFromBelow() {
	Seeker seeker;
	VHAL_CHECK(DistanceAfterRun(seeker, runTicks) <= tolerance);
}


void CheckConvergesFromAbove() {
	SeekerFromAbove seeker;
	VHAL_CHECK(DistanceAfterRun(seeker, runTicks) <= tolerance);
}


void CheckConvergesInDouble() {
	SeekerDouble seeker;
	for (uint32 tick = 0; tick < runTicks; tick = tick + 1) {
		const double probe = seeker.Input();
		const double measured = 1.0 - (probe - 0.6) * (probe - 0.6);
		seeker.Update(measured);
	}
	const double distance = std::fabs(seeker.Estimate() - 0.6);
	VHAL_CHECK(distance <= 0.1);
}


// The descent sign (the objective measured with the opposite sign) leaves the peak. The linearised error grows at the unstable root
// +k a G H / 2 = 0.0495 per second, so over the 200 s run the error from 0.6 grows by about e^9.9. The check is that it exceeds one.
void CheckDescentLeavesThePeak() {
	Seeker seeker;
	for (uint32 tick = 0; tick < runTicks; tick = tick + 1) {
		const float probe = seeker.Input();
		const float measured = -(1.0f - (probe - peak) * (probe - peak));
		seeker.Update(measured);
	}
	VHAL_CHECK(std::fabs(seeker.Estimate() - peak) > 1.0f);
}


// A constant offset of the objective does not move the estimate: the washout is primed at the first measurement, so the level of the
// objective does not pass into the product. The objective is 1000 + J, and the tolerance is the convergence test's.
void CheckOffsetDoesNotMove() {
	Seeker seeker;
	for (uint32 tick = 0; tick < runTicks; tick = tick + 1) {
		const float probe = seeker.Input();
		const float measured = 1000.0f + 1.0f - (probe - peak) * (probe - peak);
		seeker.Update(measured);
	}
	VHAL_CHECK(std::fabs(seeker.Estimate() - peak) <= tolerance);
}


// The estimate is held at the limit when the peak lies beyond it, and no probe leaves the limits.
void CheckLimitsHoldTheProbe() {
	LimitedSeeker seeker;
	bool inside = true;
	for (uint32 tick = 0; tick < runTicks; tick = tick + 1) {
		const float probe = seeker.Input();
		if (probe > 1.0f || probe < -1.0f) {
			inside = false;
		}
		const float measured = 1.0f - (probe - 3.0f) * (probe - 3.0f);
		seeker.Update(measured);
	}
	VHAL_CHECK(inside);
	VHAL_CHECK(seeker.Estimate() == 1.0f);
}


// The washout is LowPassFilter primed at the first measurement. From a zero start (the first measurement is zero) the estimate equals a
// reference chain of two unprimed LowPassFilter instances with the same time constants. The reference takes the seeker's own probe,
// so the dither sine is the one the seeker used.
void CheckWashoutIsLowPassFromZero() {
	SeekerDouble seeker;
	LowPassFilter<double> washout(1.0 / (2.0 * 3.14159265358979323846 * 0.2), 0.001);
	LowPassFilter<double> demodulation(1.0 / (2.0 * 3.14159265358979323846 * 0.5), 0.001);
	double reference = 0.0;
	for (uint32 tick = 0; tick < 2000; tick = tick + 1) {
		const double probe = seeker.Input();
		const double sine = (probe - reference) / 0.1;
		const double measured = tick == 0 ? 0.0 : 1.0 - (probe - 0.6) * (probe - 0.6);
		seeker.Update(measured);
		washout.Set(measured).Resolve();
		demodulation.Set((measured - washout.Get()) * sine).Resolve();
		reference = reference + 0.5 * 0.001 * demodulation.Get();
	}
	VHAL_CHECK_NEAR(seeker.Estimate(), reference, 1e-9);
}


// A probe that is not reported is returned again, without advancing the dither.
void CheckInputHoldsUntilReported() {
	Seeker seeker;
	const float first = seeker.Input();
	const float second = seeker.Input();
	VHAL_CHECK(first == second);
	VHAL_CHECK(seeker.Update(0.5f) == ResultStatus::ok);
}


// A measurement that is not finite is refused: the estimate does not move, and the same probe is still awaiting its report.
void CheckRefusedReportKeepsTheEstimate() {
	Seeker seeker;
	const float probe = seeker.Input();
	const float before = seeker.Estimate();
	VHAL_CHECK(seeker.Update(std::numeric_limits<float>::quiet_NaN()) == ResultStatus::invalidParameter);
	VHAL_CHECK(seeker.Estimate() == before);
	VHAL_CHECK(seeker.Input() == probe);
}


// A report without a probe is refused.
void CheckReportWithoutProbeRefused() {
	Seeker seeker;
	VHAL_CHECK(seeker.Update(0.5f) == ResultStatus::invalidParameter);
}


}


int main() {
	CheckConvergesFromBelow();
	CheckConvergesFromAbove();
	CheckConvergesInDouble();
	CheckDescentLeavesThePeak();
	CheckOffsetDoesNotMove();
	CheckWashoutIsLowPassFromZero();
	CheckLimitsHoldTheProbe();
	CheckInputHoldsUntilReported();
	CheckRefusedReportKeepsTheEstimate();
	CheckReportWithoutProbeRefused();
	return VhalCheck::Finish("TestExtremumSeeker");
}
