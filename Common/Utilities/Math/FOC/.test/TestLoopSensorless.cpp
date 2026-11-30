#include "FOCCheck.h"
#include <Utilities/Math/FOC/Loop.h>
#include <Utilities/Math/FOC/SlidingModeObserver.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Result/ResultStatus.h>
#include <cmath>
#include <complex>
#include <cstdio>
#include <limits>
#include <numbers>
#include <type_traits>


// Host checks of the sensorless angle (SensorlessSmo) and of its per-tick estimator (SensorlessEstimator). The motor and the bases
// are those of the observer's own checks (TestFOCEstimators.cpp): Rs 2, Ls 0.2, Ib 4/311, Vb 1, and a sample rate of 10 kHz. The
// observer gains are Kslide 0.5, Kslf 0.1 and E0 0.5; psi is 0.001 Wb, the converged fraction 0.5 and the speed period 40 ticks.
//
// (a) The uncompensated angle is the observer's angle. Each run feeds the same quantized inputs to the module's estimator and to a
//     double observer of the same constants and gains, the voltage through InversePark. A float and an IQ<24, 64> differ from the
//     double by their rounding; the bounds are the observer's own (TestFOCEstimators.cpp: 1e-5 turn for float and IQ24), since the
//     inputs are of the same size. A double estimator has no rounding of its own: its bound is 1e-9 turn.
// (b) The compensation is the filter's phase. At the held speed w (turns per tick) the phase of the back EMF filter is computed in
//     the test in double from its transfer function H(z) = K / (1 - (1 - K) z^-1) at z = exp(j 2 pi w): the lag is -arg H(e^{j 2 pi w})
//     in turns. The estimator's compensated angle minus its uncompensated angle must equal it, for w from 0.001 to 0.015 turn per
//     tick (20 Hz to 150 Hz at 10 kHz; the corner of this filter is K fs / (2 pi) = 159 Hz, w = 0.0159).
//     Derivation of the float bound (1e-6 turn; the derivation gives 4.6e-7): phi = atan2(a, b) with a = (1 - K) sin w and b = 1 -
//     (1 - K) cos w. The sine and cosine of Math/Trig.h are below 2e-7 rad, so |da| <= 0.9 * 2e-7 + rounding and |db| <= 0.9 * 2e-7 +
//     2^-24 (about 2.4e-7 together). At K = 0.1 and w = 0.015, a = 0.085 and b = 0.104, so |dphi/da| = b / (a^2 + b^2) = 5.8 and
//     |dphi/db| = a / (a^2 + b^2) = 4.7: 5.8 * 1.8e-7 + 4.7 * 2.4e-7 = 2.2e-6 rad. The atan2 of Math/Trig.h adds 5e-7 rad, and the
//     sum and the final Fraction round at 2^-25 turn: the total is 2.7e-6 rad, which is 4.3e-7 turn; the bound is 1e-6 turn.
//     IQ24: sine and cosine within 1 LSB (6e-8), products within 1 LSB, atan2 within the IQ atan2 bound (below); the sensitivity
//     gives 5.8 * 1e-7 + 4.7 * 1.2e-7 = 1.1e-6 rad plus the atan2, and the bound is 3e-6 turn. A double instance has no rounding of
//     its own: its bound is 1e-9 turn.
// (c) The speed estimate on a known angle sequence. The angle advances by w0 = 0.0123 turn per tick from 0.9, across the wrap. The
//     wrapped differences telescope, so each speed period's sum is 40 w0 = 0.492 turn, with the error of the two quantized end
//     points (at most one ulp of the angle, 2^-24 in float and IQ24) and the float additions of the sum (40 additions of values at most
//     0.5, each at most 2^-26 in float: 6e-7). Float: 2^-24 + 6e-7 + 2^-25 (the wrap's subtraction) = 7e-7, bound 1e-6 turn. IQ24: the sums
//     are exact, two LSB (2^-23 = 1.2e-7) bound. Double: 1e-12.
// (d) The setters: the refusals keep the previous value, and a value that is not a number, or outside the domain, is invalidParameter.
// (e) Restart and Halt clear the observer and the speed memory; Stop and Start, and a non-finite tick, give zero readouts after.

namespace {

constexpr double pi = std::numbers::pi;
constexpr double sampleRate = 10000.0;
constexpr int steps = 2000;
constexpr int speedRatio = 40;


constexpr FOC::SmoConfig SmoTestConfig() {
	return FOC::SmoConfig{
		.sampleRate = 10000.0,
		.voltageBase = 1.0,
		.currentBase = 4.0 / 311.0,
		.resistance = 2.0,
		.inductance = 0.2,
		.slidingGain = 0.5,
		.filterGain = 0.1,
		.errorLimit = 0.5,
		.fluxLinkage = 0.001,
		.convergedFraction = 0.5,
		.speedRatio = 40
	};
}


template<typename T>
using Drive = FOC::Loop<+[] {
	return FOC::LoopBuilder<T>().SensorlessSmo(SmoTestConfig()).CurrentSense().VoltageMode().SinePwm();
}>;


// The value a setter of the loop takes for T: a double for a float or double loop, a float for an IQ loop (IQ.h).
template<typename T>
using SetterValue = std::conditional_t<IQType<T>, float, double>;


template<typename Loop>
auto& EstimatorOf(Loop& loop) {
	return FOC::LoopAccess::template DataOf<FOC::Tag::SensorlessSmo>(loop).estimator;
}


// (a) The estimator's uncompensated angle against the double observer on the same inputs. The double observer takes the constants
//     and gains of the T estimator, so only the arithmetic differs.
template<typename T>
void UncompensatedChecks(const char* name, double bound) {
	Drive<T> loop;
	FOC::SensorlessEstimator<T>& estimator = EstimatorOf(loop);
	SlidingModeObserver<double> reference;
	reference.constants.Fsmopos = FOCCheck::ToDouble(estimator.observer.constants.Fsmopos);
	reference.constants.Gsmopos = FOCCheck::ToDouble(estimator.observer.constants.Gsmopos);
	reference.Kslide = FOCCheck::ToDouble(estimator.observer.Kslide);
	reference.Kslf = FOCCheck::ToDouble(estimator.observer.Kslf);
	reference.E0 = FOCCheck::ToDouble(estimator.observer.E0);

	double maxError = 0;
	for (int k = 0; k < steps; k++) {
		double w = 2 * pi * 50 * k * 1e-4;
		double turns = 50.0 * k * 1e-4;
		turns -= std::floor(turns);
		T vd = FOCCheck::FromDouble<T>(0.3 * std::cos(w));
		T vq = FOCCheck::FromDouble<T>(0.2 * std::sin(w));
		T theta = FOCCheck::FromDouble<T>(turns);
		T iAlpha = FOCCheck::FromDouble<T>(0.8 * std::cos(w));
		T iBeta = FOCCheck::FromDouble<T>(0.8 * std::sin(w));

		double alpha = 0;
		double beta = 0;
		FOC::InversePark<double>(FOCCheck::ToDouble(vd), FOCCheck::ToDouble(vq), FOCCheck::ToDouble(theta), alpha, beta);
		reference.Set(alpha, beta, FOCCheck::ToDouble(iAlpha), FOCCheck::ToDouble(iBeta)).Resolve();

		estimator.template Resolve<false>(vd, vq, theta, iAlpha, iBeta);
		maxError = std::fmax(maxError, FOCCheck::CircularError(FOCCheck::ToDouble(estimator.observerAngle), reference.Get().theta));
	}

	char label[128];
	std::snprintf(label, sizeof label, "SensorlessSmo uncompensated angle equals the observer %s", name);
	FOCCheck::Report(label, maxError, bound, __LINE__);
}


// The lag of the filter at the electrical frequency w (turns per tick), in turns: -arg H(e^{j 2 pi w}) / 2 pi with
// H(z) = K / (1 - (1 - K) z^-1), in double.
double FilterLagTurns(double filterGain, double w) {
	std::complex<double> z = std::exp(std::complex<double>(0.0, -2.0 * pi * w));
	std::complex<double> h = filterGain / (1.0 - (1.0 - filterGain) * z);
	return -std::arg(h) / (2.0 * pi);
}


// (b) The compensated angle minus the uncompensated one, at a held speed, against the filter's lag.
template<typename T>
void CompensationChecks(const char* name, double bound) {
	Drive<T> loop;
	FOC::SensorlessEstimator<T>& estimator = EstimatorOf(loop);
	const double filterGain = FOCCheck::ToDouble(estimator.observer.Kslf);
	const double frequencies[] = {0.001, 0.002, 0.005, 0.010, 0.015};

	double maxError = 0;
	int k = 0;
	for (double w : frequencies) {
		// The held speed of the speed period is w ticks of turns per tick, in turns per period.
		estimator.measure.Reset();
		estimator.measure.speed = FOCCheck::FromDouble<T>(w * speedRatio);

		double turns = 50.0 * k * 1e-4;
		turns -= std::floor(turns);
		T vd = FOCCheck::FromDouble<T>(0.3 * std::cos(2 * pi * 50 * k * 1e-4));
		T vq = FOCCheck::FromDouble<T>(0.2 * std::sin(2 * pi * 50 * k * 1e-4));
		T iAlpha = FOCCheck::FromDouble<T>(0.8 * std::cos(2 * pi * 50 * k * 1e-4));
		T iBeta = FOCCheck::FromDouble<T>(0.8 * std::sin(2 * pi * 50 * k * 1e-4));
		T compensated = estimator.template Resolve<false>(vd, vq, FOCCheck::FromDouble<T>(turns), iAlpha, iBeta);
		double lag = FOCCheck::CircularError(FOCCheck::ToDouble(compensated), FOCCheck::ToDouble(estimator.observerAngle));
		maxError = std::fmax(maxError, std::fabs(lag - FilterLagTurns(filterGain, FOCCheck::ToDouble(estimator.measure.speed) / speedRatio)));
		k += 100;
	}

	char label[128];
	std::snprintf(label, sizeof label, "SensorlessSmo lag compensation equals the filter phase %s", name);
	FOCCheck::Report(label, maxError, bound, __LINE__);
}


// (c) The speed estimate on a known angle sequence, across the wrap, against its exact value.
template<typename T>
void SpeedChecks(const char* name, double bound) {
	Drive<T> loop;
	FOC::SensorlessEstimator<T>& estimator = EstimatorOf(loop);
	const double rate = 0.0123;
	const double expected = speedRatio * rate;

	double maxError = 0;
	int doneCount = 0;
	int doneWrong = 0;
	estimator.measure.Reset();
	for (int k = 0; k <= 3 * speedRatio; k++) {
		double angle = 0.9 + k * rate;
		angle -= std::floor(angle);
		bool done = estimator.measure.Measure(FOCCheck::FromDouble<T>(angle), speedRatio);
		if (done) {
			doneCount++;
			maxError = std::fmax(maxError, std::fabs(FOCCheck::ToDouble(estimator.measure.speed) - expected));
			// The period ends on the 40th difference after the first tick, which only primes the angle.
			if (k % speedRatio != 0) {
				doneWrong++;
			}
		}
	}

	char label[128];
	std::snprintf(label, sizeof label, "SensorlessSmo speed periods end on their ratio %s", name);
	FOCCheck::Expect(doneCount == 3 && doneWrong == 0, label, __LINE__);
	std::snprintf(label, sizeof label, "SensorlessSmo speed equals 40 times the rate across the wrap %s", name);
	FOCCheck::Report(label, maxError, bound, __LINE__);
}


// (d) The setters: the value of each refusal, and the previous value kept.
template<typename T>
void SetterChecks(const char* name) {
	Drive<T> loop;
	using V = SetterValue<T>;
	const V nan = std::numeric_limits<V>::quiet_NaN();
	const V infinity = std::numeric_limits<V>::infinity();
	// A sliding gain whose sliding term 2 (2 Kslide E0)^2 leaves the range of T: 2 sqrt(maxAbs) gives 2 L^2 above maxAbs.
	const V tooLarge = static_cast<V>(2.0 * std::sqrt(NumberRange<T>::maxAbs));

	char label[128];
	std::snprintf(label, sizeof label, "SensorlessSmo SetFilterGain takes 0.25 %s", name);
	FOCCheck::Expect(loop.SetFilterGain(0.25f) == ResultStatus::ok, label, __LINE__);
	std::snprintf(label, sizeof label, "SensorlessSmo SetFilterGain refuses 1.5 with invalidParameter %s", name);
	FOCCheck::Expect(loop.SetFilterGain(1.5f) == ResultStatus::invalidParameter, label, __LINE__);
	std::snprintf(label, sizeof label, "SensorlessSmo SetFilterGain refuses 0 with invalidParameter %s", name);
	FOCCheck::Expect(loop.SetFilterGain(0.0f) == ResultStatus::invalidParameter, label, __LINE__);
	std::snprintf(label, sizeof label, "SensorlessSmo SetFilterGain refuses NaN with invalidParameter %s", name);
	FOCCheck::Expect(loop.SetFilterGain(std::numeric_limits<float>::quiet_NaN()) == ResultStatus::invalidParameter, label, __LINE__);
	std::snprintf(label, sizeof label, "SensorlessSmo SetFilterGain takes 1 %s", name);
	FOCCheck::Expect(loop.SetFilterGain(1.0f) == ResultStatus::ok, label, __LINE__);
	std::snprintf(label, sizeof label, "SensorlessSmo SetFilterGain keeps the value after a refusal %s", name);
	FOCCheck::Expect(FOCCheck::ToDouble(EstimatorOf(loop).observer.Kslf) == 1.0, label, __LINE__);
	loop.SetFilterGain(0.25f);

	std::snprintf(label, sizeof label, "SensorlessSmo SetSlidingGain refuses NaN with invalidParameter %s", name);
	FOCCheck::Expect(loop.SetSlidingGain(nan) == ResultStatus::invalidParameter, label, __LINE__);
	std::snprintf(label, sizeof label, "SensorlessSmo SetSlidingGain refuses infinity with invalidParameter %s", name);
	FOCCheck::Expect(loop.SetSlidingGain(infinity) == ResultStatus::invalidParameter, label, __LINE__);
	std::snprintf(label, sizeof label, "SensorlessSmo SetSlidingGain refuses -1 with invalidParameter %s", name);
	FOCCheck::Expect(loop.SetSlidingGain(static_cast<V>(-1)) == ResultStatus::invalidParameter, label, __LINE__);
	std::snprintf(label, sizeof label, "SensorlessSmo SetSlidingGain refuses the sliding term out of range with outOfRange %s", name);
	FOCCheck::Expect(loop.SetSlidingGain(tooLarge) == ResultStatus::outOfRange, label, __LINE__);
	std::snprintf(label, sizeof label, "SensorlessSmo SetSlidingGain keeps the gain after the refusals %s", name);
	FOCCheck::Expect(FOCCheck::ToDouble(EstimatorOf(loop).observer.Kslide) == 0.5, label, __LINE__);
	std::snprintf(label, sizeof label, "SensorlessSmo SetSlidingGain takes 0.8 %s", name);
	FOCCheck::Expect(loop.SetSlidingGain(static_cast<V>(0.8)) == ResultStatus::ok, label, __LINE__);
}


// (e) Stop and Start, and a non-finite tick, clear the readouts; the state is non-zero before them.
template<typename T>
void ClearChecks(const char* name) {
	Drive<T> loop;
	for (int k = 0; k < 200; k++) {
		double w = 2 * pi * 50 * k * 1e-4;
		loop.SetPhaseCurrents(FOCCheck::FromDouble<T>(0.8 * std::cos(w)), FOCCheck::FromDouble<T>(0.8 * std::sin(w - 2.0 * pi / 3.0)));
		loop.Resolve();
	}
	char label[128];
	std::snprintf(label, sizeof label, "SensorlessSmo the observer angle is set before Stop %s", name);
	FOCCheck::Expect(FOCCheck::ToDouble(loop.GetObserverAngle()) != 0.0, label, __LINE__);

	loop.Stop();
	loop.Start();
	std::snprintf(label, sizeof label, "SensorlessSmo Start clears the observer angle %s", name);
	FOCCheck::Expect(FOCCheck::ToDouble(loop.GetObserverAngle()) == 0.0, label, __LINE__);
	std::snprintf(label, sizeof label, "SensorlessSmo Start clears the speed %s", name);
	FOCCheck::Expect(FOCCheck::ToDouble(loop.GetEstimatedSpeed()) == 0.0, label, __LINE__);
	std::snprintf(label, sizeof label, "SensorlessSmo Start clears the converged state %s", name);
	FOCCheck::Expect(!loop.IsConverged(), label, __LINE__);
}


// The non-finite tick of a float or double loop (IQ has none): the zero vector, and the readouts cleared through Halt.
template<typename T>
void HaltChecks(const char* name) {
	Drive<T> loop;
	for (int k = 0; k < 200; k++) {
		double w = 2 * pi * 50 * k * 1e-4;
		loop.SetPhaseCurrents(FOCCheck::FromDouble<T>(0.8 * std::cos(w)), FOCCheck::FromDouble<T>(0.8 * std::sin(w - 2.0 * pi / 3.0)));
		loop.Resolve();
	}
	loop.SetPhaseCurrents(std::numeric_limits<T>::quiet_NaN(), T(0));
	loop.Resolve();
	char label[128];
	std::snprintf(label, sizeof label, "SensorlessSmo a non-finite tick clears the observer angle %s", name);
	FOCCheck::Expect(loop.GetObserverAngle() == T(0), label, __LINE__);
	std::snprintf(label, sizeof label, "SensorlessSmo a non-finite tick clears the speed %s", name);
	FOCCheck::Expect(loop.GetEstimatedSpeed() == T(0), label, __LINE__);
}

}


int main() {
	UncompensatedChecks<float>("float", 1e-5);
	UncompensatedChecks<IQ<24, 64>>("IQ24", 1e-5);
	UncompensatedChecks<double>("double", 1e-9);

	CompensationChecks<float>("float", 1e-6);
	CompensationChecks<IQ<24, 64>>("IQ24", 3e-6);
	CompensationChecks<double>("double", 1e-9);

	SpeedChecks<float>("float", 1e-6);
	SpeedChecks<IQ<24, 64>>("IQ24", 1.2e-7);
	SpeedChecks<double>("double", 1e-12);

	SetterChecks<float>("float");
	SetterChecks<double>("double");
	SetterChecks<IQ<24, 64>>("IQ24");

	ClearChecks<float>("float");
	ClearChecks<double>("double");
	ClearChecks<IQ<24, 64>>("IQ24");
	HaltChecks<float>("float");
	HaltChecks<double>("double");

	return FOCCheck::Finish();
}
