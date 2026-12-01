#include <Utilities/Math/Control/Smith/SmithPredictor.h>
#include <Utilities/Math/Filter/FirstOrderSection.h>
#include <Utilities/Math/PID/Controller.h>
#include <Utilities/Math/Signal/DelayLine.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstddef>
#include <limits>
#include <vector>


// Host tests of the Smith predictor: a first-order nominal model, optionally with an integrator, and a delay line of the model's
// output around a PID controller. The plant of each test is the same first-order section with its output delayed by a number of
// periods, and the reference is a PID on the undelayed model output, driven by the same applied input.
//
// The model: K / (tau s + 1), with K = 1 and tau = 2 periods, discretized by the trapezoid of one period (Tustin with h = 1):
//   y[n] = b0 (x[n] + x[n-1]) - a1 y[n-1],  b0 = K / (1 + 2 tau) = 1/5,  a1 = (1 - 2 tau) / (1 + 2 tau) = -3/5.
// The integrator 1 / s, by the same trapezoid: y[n] = 0.5 (x[n] + x[n-1]) + y[n-1]. The largest configuration puts the integrator
// before the first-order section, as the predictor does.
//
// The checks are exact. The predictor's feedback is ym + (y - ymd), and with a matched delay y equals ymd bit for bit, so the feedback
// is ym bit for bit, and the reference PID and the predictor's PID run the same arithmetic on the same values. The integrator and
// the first-order section are the same FirstOrderSection type with the same coefficients, so the model outputs are equal too.


namespace {


constexpr std::size_t Ticks = 200;


// The reference: a PID on the undelayed model output, and the model driven by the applied input. The plant is the model with its
// output delayed by plantDelay periods. The predictor's model is the same computation, so its output is the reference's output.
// From checkFrom on, the predictor's applied input must equal the reference's bit for bit. At adjustTick the predictor's nominal
// delay is set to adjustedDelay (no adjustment when adjustTick is not below Ticks).
template<typename T, typename Loop, typename RefPid>
void RunAgainstUndelayed(
	Loop& loop,
	RefPid& refPid,
	bool integrator,
	std::size_t plantDelay,
	std::size_t checkFrom,
	std::size_t adjustTick,
	std::size_t adjustedDelay) {
	const T reference = T(1);
	loop.SetReference(reference);
	refPid.SetReference(reference);

	FirstOrderSection<T> lag;
	Discretize::FirstOrderCoefficients<T> lagCoefficients;
	lagCoefficients.b0 = T(1) / T(5);
	lagCoefficients.b1 = T(1) / T(5);
	lagCoefficients.a1 = T(-3) / T(5);
	VHAL_CHECK(lag.Set(lagCoefficients) == ResultStatus::ok);

	FirstOrderSection<T> pure;
	Discretize::FirstOrderCoefficients<T> pureCoefficients;
	pureCoefficients.b0 = T(1) / T(2);
	pureCoefficients.b1 = T(1) / T(2);
	pureCoefficients.a1 = T(-1);
	VHAL_CHECK(pure.Set(pureCoefficients) == ResultStatus::ok);

	Signal::DelayLine<T, 16> plant;
	T modelOutput = T(0);

	for (std::size_t tick = 0; tick < Ticks; tick++) {
		if (tick == adjustTick) {
			VHAL_CHECK(loop.SetNominalDelay(adjustedDelay) == ResultStatus::ok);
		}

		const T measurement = plant.Delayed(plantDelay);
		plant.Push(modelOutput);

		const T command = loop.Resolve(measurement);

		refPid.SetFeedback(modelOutput).Resolve();
		const T referenceCommand = refPid.Get();
		if (tick >= checkFrom) {
			VHAL_CHECK(command == referenceCommand);
		}

		T modelInput = command;
		if (integrator) {
			modelInput = pure.Process(modelInput);
		}
		modelOutput = lag.Process(modelInput);
	}
}


template<typename T>
using SmallestPid = PID::Controller<+[] {
	return PID::Builder<T>()
		.Proportional(T(1))
		.FixedRate(10);
}>;


template<typename T>
using LargestPid = PID::Controller<+[] {
	return PID::Builder<T>()
		.Proportional(T(1))
		.Integral(T(0.5))
		.FixedRate(10);
}>;


template<typename T>
using Smallest = Control::SmithPredictor<SmallestPid<T>, +[] {
	return Control::SmithBuilder<T>()
		.MaxDelay(16)
		.FirstOrder(T(1), T(2))
		.NominalDelay(4);
}>;


// The modules in another order: NominalDelay before MaxDelay, and Integrator before FirstOrder with MaxDelay last. The finished
// configurations are the same as Smallest and Largest, so the runs are the same matched runs.
template<typename T>
using ReorderedSmallest = Control::SmithPredictor<SmallestPid<T>, +[] {
	return Control::SmithBuilder<T>()
		.NominalDelay(4)
		.MaxDelay(16)
		.FirstOrder(T(1), T(2));
}>;


template<typename T>
using ReorderedLargest = Control::SmithPredictor<LargestPid<T>, +[] {
	return Control::SmithBuilder<T>()
		.Integrator()
		.FirstOrder(T(1), T(2))
		.NominalDelay(4)
		.MaxDelay(16);
}>;


// The boundary of the builder rule: half a period is accepted (a pole at zero), and the predictor builds and steps with it.
template<typename T>
using Boundary = Control::SmithPredictor<SmallestPid<T>, +[] {
	return Control::SmithBuilder<T>()
		.MaxDelay(16)
		.FirstOrder(T(1), T(0.5))
		.NominalDelay(4);
}>;


template<typename T>
using Largest = Control::SmithPredictor<LargestPid<T>, +[] {
	return Control::SmithBuilder<T>()
		.MaxDelay(16)
		.FirstOrder(T(1), T(2))
		.Integrator()
		.NominalDelay(4);
}>;


// The matched delay: the nominal delay of the predictor is the plant's delay, so the feedback is the undelayed output.
template<typename T>
void CheckSmallestMatchesUndelayed() {
	Smallest<T> loop;
	SmallestPid<T> refPid;
	RunAgainstUndelayed<T>(loop, refPid, false, 4, 0, Ticks, 0);
}


// The integrator and the matched delay: the reference model has the integrator in front of the first-order section.
template<typename T>
void CheckLargestMatchesUndelayed() {
	Largest<T> loop;
	LargestPid<T> refPid;
	RunAgainstUndelayed<T>(loop, refPid, true, 4, 0, Ticks, 0);
}


// The builder accepts the modules in any order, and the finished configuration decides: the reordered predictors run the matched
// checks of the ordered ones, bit for bit.
template<typename T>
void CheckModulesInAnyOrder() {
	ReorderedSmallest<T> smallest;
	SmallestPid<T> smallestRef;
	RunAgainstUndelayed<T>(smallest, smallestRef, false, 4, 0, Ticks, 0);

	ReorderedLargest<T> largest;
	LargestPid<T> largestRef;
	RunAgainstUndelayed<T>(largest, largestRef, true, 4, 0, Ticks, 0);
}


// A NaN measurement reaches the model output and the delay line, and no later tick clears it: the command is NaN on the tick after
// the NaN too. Reset clears the model, the delay line and the PID, and keeps the nominal delay, so the matched run after Reset is exact
// from its first tick, bit for bit, against a new reference.
template<typename T>
void CheckResetAfterNaN() {
	Smallest<T> loop;
	loop.SetReference(T(1));
	VHAL_CHECK(std::isnan(loop.Resolve(std::numeric_limits<T>::quiet_NaN())));
	VHAL_CHECK(std::isnan(loop.Resolve(T(0))));
	loop.Reset();

	SmallestPid<T> refPid;
	RunAgainstUndelayed<T>(loop, refPid, false, 4, 0, Ticks, 0);
}


// A refused delay keeps the nominal delay: after the refusals the matched run is still exact from the first tick.
template<typename T>
void CheckRefusedDelayKeepsModel() {
	Smallest<T> loop;
	SmallestPid<T> refPid;
	VHAL_CHECK(loop.SetNominalDelay(0) == ResultStatus::invalidParameter);
	VHAL_CHECK(loop.SetNominalDelay(17) == ResultStatus::outOfRange);
	RunAgainstUndelayed<T>(loop, refPid, false, 4, 0, Ticks, 0);
}


// The run-time setter: the predictor starts with a delay of four periods and the plant has six. At tick 50 the setter moves the
// nominal delay to six, and from that tick on the feedback is the undelayed output, bit for bit. The PID of the smallest
// configuration is proportional, so the reference, which starts at tick 0, has no state that the mismatch before tick 50 changes.
template<typename T>
void CheckSetNominalDelayReachesMatch() {
	Smallest<T> loop;
	SmallestPid<T> refPid;
	RunAgainstUndelayed<T>(loop, refPid, false, 6, 50, 50, 6);
	VHAL_CHECK(loop.SetNominalDelay(16) == ResultStatus::ok);
}


// At half a period the model's pole is zero (b0 = b1 = 1/2, a1 = 0), and the predictor builds and runs with a unit reference and a
// measurement of zero. The steady command is the reference times the proportional gain 1: in steady state the model output is constant,
// so the predictor's feedback (the model output less its delayed copy, plus the measurement, which is zero) is zero, and u = 1 * 1 = 1.
// The feedback is not zero from the first tick, and it is not zero in finite time: the PID output feeds the model, so the closed loop is
// a linear recurrence in the command deviation, w_k = -(w_{k-1} + w_{k-2}) / 2 + (w_{k-5} + w_{k-6}) / 2, whose transient decays. A probe
// of that recurrence gives a residual of 3e-5 at the last tick. Every command is finite (a NaN fails the check), and the last one is the
// steady value to 1e-3, the tolerance this run uses for that decayed transient.
template<typename T>
void CheckBoundaryBuilds() {
	Boundary<T> loop;
	loop.SetReference(T(1));
	T command = T(0);
	for (std::size_t tick = 0; tick < Ticks; ++tick) {
		command = loop.Resolve(T(0));
		VHAL_CHECK(std::isfinite(command));
	}
	VHAL_CHECK_NEAR(command, T(1), T(1e-3));
}


template<typename T>
void CheckSetterAcceptsTheRange() {
	Smallest<T> loop;
	VHAL_CHECK(loop.SetNominalDelay(1) == ResultStatus::ok);
	VHAL_CHECK(loop.SetNominalDelay(16) == ResultStatus::ok);
	VHAL_CHECK(loop.SetNominalDelay(0) == ResultStatus::invalidParameter);
	VHAL_CHECK(loop.SetNominalDelay(17) == ResultStatus::outOfRange);
}


// The mismatched delay. The model lag is the one of the header, M(z) = z^-1 0.2 (z + 1) / (z - 0.6), with the model period in front. The
// true delay is Dt periods and the predictor's nominal delay Dm, and the feedback is ym + (y - ymd) with y = z^-Dt ym and ymd = z^-Dm ym.
// With a proportional gain K the closed loop is 1 + K (1 + z^-Dt - z^-Dm) M(z) = 0. Multiplying by z^(Dt+1) (z - 0.6) gives the
// characteristic polynomial
//   P(z) = z^(Dt+1) (z - 0.6) + 0.2 K (z + 1) (z^Dt + 1 - z^(Dt - Dm)).
// For Dt = Dm the second part is 0.2 K (z + 1) z^Dt, so P = z^Dt (z^2 + (0.2 K - 0.6) z + 0.2 K). With K = 2 that quadratic has the complex
// roots of modulus sqrt(0.4), which is inside the unit circle. The stability condition is that every root of P has modulus below one.
// The roots are found numerically (Durand-Kerner, in double) and the check is on the largest modulus. With K = 2 and Dm = 4 the mismatch
// Dt = 5 gives a largest modulus of about 1.0354, which is outside, so that loop is unstable; with K = 1 the same mismatch gives about
// 0.9004, which is inside. The predictor is run against the recurrence of the same equations in plain arithmetic, so the characteristic
// polynomial is tied to the code, not only to the roots.
constexpr std::size_t MismatchTrueDelay = 5;
constexpr std::size_t MismatchNominalDelay = 4;
constexpr double MismatchGain = 2.0;


using MismatchPid = PID::Controller<+[] {
	return PID::Builder<double>()
		.Proportional(2.0)
		.FixedRate(10);
}>;


using MismatchLoop = Control::SmithPredictor<MismatchPid, +[] {
	return Control::SmithBuilder<double>()
		.MaxDelay(16)
		.FirstOrder(1.0, 2.0)
		.NominalDelay(4);
}>;


// The lag of the header, y[n] = 0.2 (x[n] + x[n-1]) + 0.6 y[n-1], in plain arithmetic: the model's and the plant's own recurrence.
struct PlainLag {
	double previous = 0.0;
	double output = 0.0;


	void Advance(double input) {
		output = 0.2 * (input + previous) + 0.6 * output;
		previous = input;
	}
};


// The value pushed steps ticks ago: history holds one value per tick before the current one, zero before the first tick.
double Delayed(const std::vector<double>& history, std::size_t steps) {
	return steps <= history.size() ? history[history.size() - steps] : 0.0;
}


// The characteristic polynomial P(z) of the mismatched loop, by ascending power of z (the coefficient of z^p at index p).
std::vector<double> MismatchCharacteristic(std::size_t trueDelay, std::size_t nominalDelay, double gain) {
	std::vector<double> poly(trueDelay + 3, 0.0);
	poly[trueDelay + 2] += 1.0;
	poly[trueDelay + 1] += -0.6;

	// 0.2 gain (z + 1) (z^Dt + 1 - z^(Dt - Dm)): a term c z^p gives 0.2 gain c (z^(p+1) + z^p).
	const std::array<double, 3> coefficients{1.0, 1.0, -1.0};
	const std::array<std::size_t, 3> powers{trueDelay, 0, trueDelay - nominalDelay};
	for (std::size_t term = 0; term < 3; term++) {
		poly[powers[term] + 1] += 0.2 * gain * coefficients[term];
		poly[powers[term]] += 0.2 * gain * coefficients[term];
	}
	return poly;
}


// The largest modulus of the roots of a monic polynomial (ascending coefficients), by Durand-Kerner with 2000 Jacobi sweeps.
double MaxRootModulus(const std::vector<double>& poly) {
	const std::size_t degree = poly.size() - 1;
	std::vector<std::complex<double>> roots(degree);
	for (std::size_t i = 0; i < degree; i++) {
		roots[i] = std::pow(std::complex<double>(0.4, 0.9), static_cast<double>(i));
	}

	for (int sweep = 0; sweep < 2000; sweep++) {
		std::vector<std::complex<double>> next(degree);
		for (std::size_t i = 0; i < degree; i++) {
			std::complex<double> value(0.0, 0.0);
			for (std::size_t p = degree + 1; p-- > 0;) {
				value = value * roots[i] + poly[p];
			}
			std::complex<double> denominator(1.0, 0.0);
			for (std::size_t j = 0; j < degree; j++) {
				if (j != i) {
					denominator *= roots[i] - roots[j];
				}
			}
			next[i] = roots[i] - value / denominator;
		}
		roots = next;
	}

	double largest = 0.0;
	for (const std::complex<double>& root : roots) {
		largest = std::max(largest, std::abs(root));
	}
	return largest;
}


// The predictor's commands against the recurrence of the header, in lockstep for 100 ticks. Each side measures from its own plant, which
// the side's own command drives, so the commands agree only while both follow the same equations. The mismatch makes the run grow to
// about 33 (1.0354 to the power 100). The tolerance is absolute, 1e-9, on commands of order 1 to 33, and it does not scale with the run.
void CheckMismatchedRecurrence() {
	constexpr std::size_t ticks = 100;
	constexpr double tolerance = 1e-9;

	MismatchLoop loop;
	loop.SetReference(1.0);

	PlainLag refModel;
	PlainLag refPlant;
	std::vector<double> refModelHistory;
	std::vector<double> refPlantHistory;

	PlainLag plant;
	std::vector<double> plantHistory;

	for (std::size_t tick = 0; tick < ticks; tick++) {
		const double refFeedback = refModel.output + (Delayed(refPlantHistory, MismatchTrueDelay) - Delayed(refModelHistory, MismatchNominalDelay));
		const double refCommand = MismatchGain * (1.0 - refFeedback);
		refModelHistory.push_back(refModel.output);
		refPlantHistory.push_back(refPlant.output);
		refModel.Advance(refCommand);
		refPlant.Advance(refCommand);

		const double command = loop.Resolve(Delayed(plantHistory, MismatchTrueDelay));
		plantHistory.push_back(plant.output);
		plant.Advance(command);

		VHAL_CHECK_NEAR(command, refCommand, tolerance);
	}
}


// The roots. With K = 2 and Dm = 4 the matched loop (Dt = 4) has the quadratic's roots of modulus sqrt(0.4), exactly. The mismatch of one
// period (Dt = 5) is unstable, and with K = 1 the same mismatch is stable: the criterion separates the two cases.
void CheckMismatchedRoots() {
	VHAL_CHECK_NEAR(MaxRootModulus(MismatchCharacteristic(4, 4, 2.0)), std::sqrt(0.4), 1e-6);
	VHAL_CHECK(MaxRootModulus(MismatchCharacteristic(MismatchTrueDelay, MismatchNominalDelay, MismatchGain)) > 1.0);
	VHAL_CHECK(MaxRootModulus(MismatchCharacteristic(MismatchTrueDelay, MismatchNominalDelay, 1.0)) < 1.0);
}


}


int main() {
	CheckSmallestMatchesUndelayed<float>();
	CheckSmallestMatchesUndelayed<double>();
	CheckLargestMatchesUndelayed<float>();
	CheckLargestMatchesUndelayed<double>();
	CheckModulesInAnyOrder<float>();
	CheckModulesInAnyOrder<double>();
	CheckResetAfterNaN<float>();
	CheckResetAfterNaN<double>();
	CheckRefusedDelayKeepsModel<float>();
	CheckRefusedDelayKeepsModel<double>();
	CheckSetNominalDelayReachesMatch<float>();
	CheckSetNominalDelayReachesMatch<double>();
	CheckBoundaryBuilds<float>();
	CheckBoundaryBuilds<double>();
	CheckSetterAcceptsTheRange<float>();
	CheckSetterAcceptsTheRange<double>();
	CheckMismatchedRecurrence();
	CheckMismatchedRoots();

	return VhalCheck::Finish("TestSmith");
}
