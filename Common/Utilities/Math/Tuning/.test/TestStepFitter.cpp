#include <VHAL.h>
#include <Utilities/Math/Simulation/Noise.h>
#include <Utilities/Math/Tuning/Model/StepFitter.h>
#include <VhalCheck.h>
#include <cmath>
#include <limits>


// Host tests of the least-squares step fit. The record is the measured response of the test plant: a unit step at sample zero, the
// first-order plus dead time K (1 - a^(n - d)) from sample d on, with a = exp(-1 / tau). The test generates it in double with std::exp.
// The noise filter is in the fit, not in the plant: the fit filters each measured sample, and its model passes the same filter, so a
// record that is already filtered would be filtered twice and is not what the fit takes.
//
// The fit runs at a rate of 1000 Hz, so its model is in seconds: the time constant and the dead time of a sample count n are n / 1000 s.
//
// Grid: Samples 200 and Grid(16, 16). The time constants are (i + 1) 200 / 32 samples, from 6.25 to 100. The dead times are the whole
// samples nearest to j 200 / 32 = 6.25 j, which are 0, 6, 13, 19, 25, 31, 38, 44, 50, 56, 63, 69, 75, 81, 88 and 94. The test responses
// are on the grid: tau = 37.5 (i = 5) with dead time 25 (j = 4), tau = 62.5 (i = 9) with dead time 50 (j = 8), and dead time 94 (j = 15).
//
// Bounds, derived before the run. The record is exact in the model, so the cell of the truth has a residual of the rounding only. The
// gain is K = sum(y g) / sum(g^2), a ratio of two sums of 200 terms, each with a relative error of at most gamma = N u / (1 - N u), with u
// the unit roundoff (2^-24 for float, 2^-53 for double). For float gamma is 1.2e-5, and the ratio is within twice that: the gain bound is
// 1e-4 relative in float. For double the bound is 1e-10 relative. The time constant and the dead time are the grid values, which are
// exact in both types; their bound is 1e-3 samples, which is 1e-6 s at 1000 Hz. The data are generated in double, so the record carries
// its own rounding, which is at most u times the record value; that moves the gain by the same relative amount, inside the bound above.
//
// The step sizes give the gain a sign, so an upward response fitted with a step down is a negative gain and is refused as invalid.
//
// The noisy fit: the record of the plain fit with a Gaussian noise of standard deviation sigma = 0.02 on every sample, from the seeded
// Simulation::Noise (seed 12345, so the run is deterministic). The bound is derived before the run. For a fixed cell (tau, dead time) the
// gain of the fit is the linear least-squares estimate K = sum(y g) / sum(g^2), with g_k = 1 - a^(k - d) for k >= d and a = exp(-1 / tau).
// The noise is independent with variance sigma^2, so Var(K) = sigma^2 / S with S = sum(g^2), and the test computes S from the formula. The
// bound is four standard deviations: |K - 2| <= 4 sigma / sqrt(S). S is about 120 here, so the bound is about 0.007. A single draw exceeds
// it with probability about 6e-5 under the Gaussian model. The cell of the truth is checked too, so a noise that moved the choice to a
// neighbour cell is reported, and the gain is not compared with a neighbour's.
//
// Teeth: a copy of the header whose model leaves out the filter, and a copy whose dead time is one sample late, both fail the checks below
// (run in the scratch folder, not committed). A copy whose gain is scaled by 1.01 fails the noisy gain bound.


namespace {


constexpr uint32 SampleCount = 200;
constexpr uint32 CellCount = 256;
constexpr double rate = 1000.0;


// The measured record of the test plant at one sample per tick.
void Generate(double gain, double tau, uint32 dead, double* record) {
	const double pole = std::exp(-1.0 / tau);
	double power = 1.0;
	for (uint32 index = 0; index < SampleCount; index = index + 1) {
		double plant = 0.0;
		if (index >= dead) {
			plant = gain * (1.0 - power);
			power = power * pole;
		}
		record[index] = plant;
	}
}


template<typename Fit>
void CheckRecovery(double gain, double tau, uint32 dead, double gainBound) {
	using Real = typename Fit::Real;
	double record[SampleCount];
	Generate(gain, tau, dead, record);

	Fit fit;
	for (uint32 tick = 0; tick < SampleCount + CellCount; tick = tick + 1) {
		const Real sample = tick < SampleCount ? static_cast<Real>(record[tick]) : Real(0);
		const Tuning::StepFitState state = fit.Step(sample);

		if (tick + 1 < SampleCount) {
			VHAL_CHECK(state == Tuning::StepFitState::collecting);
		} else if (tick + 1 < SampleCount + CellCount) {
			VHAL_CHECK(state == Tuning::StepFitState::fitting);
		} else {
			VHAL_CHECK(state == Tuning::StepFitState::done);
		}
	}

	const Tuning::Fopdt<Real> model = fit.Model();
	VHAL_CHECK(std::fabs(static_cast<double>(model.gain) - gain) <= gainBound * gain);
	VHAL_CHECK(std::fabs(static_cast<double>(model.timeConstant) - tau / rate) <= 1e-6);
	VHAL_CHECK(std::fabs(static_cast<double>(model.deadTime) - static_cast<double>(dead) / rate) <= 1e-6);
}


// The plain fit, in float: the cell of tau 37.5 and dead time 25 with gain 2, and the state sequence of the run: collecting for the
// record, fitting for the 256 cells, done after the last.
void CheckPlainFloat() {
	using Fit = Tuning::StepFitter<+[] {
		return Tuning::StepFitterBuilder<float>()
			.Samples(200)
			.Grid(16, 16)
			.FixedRate(1000);
	}>;
	CheckRecovery<Fit>(2.0, 37.5, 25, 1e-4);
}


// The plain fit, in double, with a second cell: tau 62.5 (i = 9) and dead time 50 (j = 8), gain 0.5.
void CheckPlainDouble() {
	using Fit = Tuning::StepFitter<+[] {
		return Tuning::StepFitterBuilder<double>()
			.Samples(200)
			.Grid(16, 16)
			.FixedRate(1000);
	}>;
	CheckRecovery<Fit>(0.5, 62.5, 50, 1e-10);
}


// The top cell of the dead-time grid: j = 15 is 93.75 samples, which the grid rounds to the whole sample 94. The earlier grid stopped at
// 90 samples, so a dead time of 94 was fitted three samples short.
void CheckTopDeadTime() {
	using Fit = Tuning::StepFitter<+[] {
		return Tuning::StepFitterBuilder<float>()
			.Samples(200)
			.Grid(16, 16)
			.FixedRate(1000);
	}>;
	CheckRecovery<Fit>(2.0, 37.5, 94, 1e-4);
}


// The filtered fit: the fit filters the record with a cut-off of 20 Hz at 1000 Hz, and its model passes the same filter. The
// configuration of the owner's page: Filter(20.0) needs the sample rate, given by FixedRate.
void CheckFilteredDouble() {
	using Fit = Tuning::StepFitter<+[] {
		return Tuning::StepFitterBuilder<double>()
			.FixedRate(1000)
			.Filter(20.0)
			.Samples(200)
			.Grid(16, 16);
	}>;
	CheckRecovery<Fit>(2.0, 37.5, 25, 1e-10);
}


// The information of the gain at a cell: S = sum(g^2) over the samples from the dead time on, with g_k = 1 - a^(k - d) from the same
// recurrence as the plant.
double GainInformation(double tau, uint32 dead) {
	const double pole = std::exp(-1.0 / tau);
	double power = 1.0;
	double sum = 0.0;
	for (uint32 index = dead; index < SampleCount; index = index + 1) {
		const double g = 1.0 - power;
		sum = sum + g * g;
		power = power * pole;
	}
	return sum;
}


// The noisy fit in float, on the cell of tau 37.5 and dead time 25 with gain 2: the cell is the truth, and the gain is within the bound
// of four standard deviations of its linear estimate.
void CheckNoisyFloat() {
	using Fit = Tuning::StepFitter<+[] {
		return Tuning::StepFitterBuilder<float>()
			.Samples(200)
			.Grid(16, 16)
			.FixedRate(1000);
	}>;
	constexpr double gain = 2.0;
	constexpr double tau = 37.5;
	constexpr uint32 dead = 25;
	constexpr double sigma = 0.02;

	double record[SampleCount];
	Generate(gain, tau, dead, record);
	Simulation::Noise noise(12345u);
	for (uint32 index = 0; index < SampleCount; index = index + 1) {
		record[index] = record[index] + noise.Gaussian(sigma);
	}

	const double bound = 4.0 * sigma / std::sqrt(GainInformation(tau, dead));

	Fit fit;
	for (uint32 tick = 0; tick < SampleCount + CellCount; tick = tick + 1) {
		const float sample = tick < SampleCount ? static_cast<float>(record[tick]) : 0.0f;
		fit.Step(sample);
	}
	VHAL_CHECK(fit.State() == Tuning::StepFitState::done);

	const Tuning::Fopdt<float> model = fit.Model();
	VHAL_CHECK(std::fabs(static_cast<double>(model.timeConstant) - tau / rate) <= 1e-6);
	VHAL_CHECK(std::fabs(static_cast<double>(model.deadTime) - static_cast<double>(dead) / rate) <= 1e-6);
	VHAL_CHECK(std::fabs(static_cast<double>(model.gain) - gain) <= bound);
}


// A step down with a response that rises is a negative gain: the fit is invalid, and it stays invalid.
void CheckNegativeGainInvalid() {
	using Fit = Tuning::StepFitter<+[] {
		return Tuning::StepFitterBuilder<float>()
			.Step(-1.0f)
			.Samples(200)
			.Grid(16, 16)
			.FixedRate(1000);
	}>;
	double record[SampleCount];
	Generate(2.0, 37.5, 25, record);

	Fit fit;
	for (uint32 tick = 0; tick < SampleCount + CellCount; tick = tick + 1) {
		fit.Step(tick < SampleCount ? static_cast<float>(record[tick]) : 0.0f);
	}
	VHAL_CHECK(fit.State() == Tuning::StepFitState::invalid);
	VHAL_CHECK(fit.Step(0.0f) == Tuning::StepFitState::invalid);
}


// A NaN sample makes the state invalid at once, and the fit does not move on.
void CheckNanInvalid() {
	using Fit = Tuning::StepFitter<+[] {
		return Tuning::StepFitterBuilder<float>()
			.Samples(200)
			.Grid(16, 16)
			.FixedRate(1000);
	}>;
	Fit fit;
	VHAL_CHECK(fit.Step(0.5f) == Tuning::StepFitState::collecting);
	VHAL_CHECK(fit.Step(std::numeric_limits<float>::quiet_NaN()) == Tuning::StepFitState::invalid);
	VHAL_CHECK(fit.Step(0.5f) == Tuning::StepFitState::invalid);
}


}


int main() {
	CheckPlainFloat();
	CheckPlainDouble();
	CheckTopDeadTime();
	CheckFilteredDouble();
	CheckNoisyFloat();
	CheckNegativeGainInvalid();
	CheckNanInvalid();
	return VhalCheck::Finish("TestStepFitter");
}
