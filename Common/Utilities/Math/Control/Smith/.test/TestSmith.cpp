#include <Utilities/Math/Control/Smith/SmithPredictor.h>
#include <Utilities/Math/Filter/FirstOrderSection.h>
#include <Utilities/Math/PID/Controller.h>
#include <Utilities/Math/Signal/DelayLine.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <cmath>
#include <cstddef>
#include <limits>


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


// At half a period the model's pole is zero, and the predictor builds and runs: the command stays inside a generous bound over a
// run with a unit reference and a measurement of zero (a NaN fails both comparisons).
template<typename T>
void CheckBoundaryBuilds() {
	Boundary<T> loop;
	loop.SetReference(T(1));
	for (std::size_t tick = 0; tick < Ticks; ++tick) {
		const T command = loop.Resolve(T(0));
		VHAL_CHECK(command < T(1000) && command > T(-1000));
	}
}


template<typename T>
void CheckSetterAcceptsTheRange() {
	Smallest<T> loop;
	VHAL_CHECK(loop.SetNominalDelay(1) == ResultStatus::ok);
	VHAL_CHECK(loop.SetNominalDelay(16) == ResultStatus::ok);
	VHAL_CHECK(loop.SetNominalDelay(0) == ResultStatus::invalidParameter);
	VHAL_CHECK(loop.SetNominalDelay(17) == ResultStatus::outOfRange);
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

	return VhalCheck::Finish("TestSmith");
}
