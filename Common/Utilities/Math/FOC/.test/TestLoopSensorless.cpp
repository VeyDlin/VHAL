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
// (b) The compensation is minus the phase of the observer's transfer T (SensorlessSmo.h, the header's derivation). The test computes
//     T in double from the closed form, with F, G and the plant's factor c of the configuration, at w from 0.001 to 0.015 turn per tick
//     (20 Hz to 150 Hz at 10 kHz), and the estimator's compensated angle minus its uncompensated one must equal -arg T / 2 pi.
//     Float bound, 1e-6 turn (the derivation gives about 4e-7; the measured value is 5e-7): the retune forms about twenty products and
//     quotients of values of order one, each with a rounding of 2^-24 relative, and the transfer's phase has sensitivity of order one to
//     them (|T| is 0.45), so the phase error is about 2e-6 rad, which is 3e-7 turn; the float atan2 adds 5e-7 rad, 8e-8 turn. The
//     plant's 1 - F is taken as -expm1, as the observer's G is, so c G has no cancellation. IQ24: the same retune in float and the
//     rounding of the result to the IQ (6e-8 turn); the bound is 3e-6 turn. A double instance has no rounding of its own: 1e-9 turn.
// (b') The transfer itself: the estimator fed the discrete plant with a rotating back EMF (no voltage, the plant I_k = F I_{k-1} -
//     G c E_{k-1} in double) against T E_k, with the stored lag and |T| at the speed of the run. The closed form is the check of the
//     derivation: double agrees to 1e-14. The float and IQ24 bounds are 1e-5 for the lag (turns), for |T| (absolute, |T| is 0.45) and for e
//     (per unit of Vb; the per-tick rounding is about 3e-8 per unit, and the bound is the observer's class of 1e-5 of
//     TestFOCEstimators.cpp, which these runs stay well inside: 2.6e-7 measured). Double: 1e-9.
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


// The motor and the observer of the unit checks, in double, from the values of the configuration: F, G and the plant factor c.
struct TransferReference {
	std::complex<double> q;
	std::complex<double> factor;
	double f = 0;
	double g = 0;
};


// The discrete plant of the observer at the electrical frequency w (turns per tick), in double, from the closed form of
// SensorlessSmo.h: F = exp(-Rs Ts / Ls), G = Vb / (Ib Rs) (1 - F), Q = exp(j 2 pi w), c = Rs (Q - F) / ((Rs + j W Ls)(1 - F)) with
// W = 2 pi w / Ts.
TransferReference PlantAt(double w) {
	const double ts = 1.0 / 10000.0;
	const double rs = 2.0;
	const double ls = 0.2;
	const double ib = 4.0 / 311.0;
	const double vb = 1.0;
	TransferReference reference;
	reference.f = std::exp(-rs * ts / ls);
	reference.g = vb / ib / rs * (1.0 - reference.f);
	reference.q = std::exp(std::complex<double>(0.0, 2.0 * pi * w));
	const double omega = 2.0 * pi * w / ts;
	reference.factor = rs * (reference.q - reference.f) / (std::complex<double>(rs, omega * ls) * (1.0 - reference.f));
	return reference;
}


// The observer's transfer T (e per unit of E) in the boundary layer, in double: c K Q D G / ((Q - F)(Q - 1 + K) + G D ((1 + K) Q - (1 - K))),
// with D = 2 Kslide.
std::complex<double> TransferAt(double w, double filterGain, double slidingGain) {
	const TransferReference plant = PlantAt(w);
	const double d = 2.0 * slidingGain;
	const std::complex<double> q = plant.q;
	const std::complex<double> numerator = plant.factor * filterGain * q * d * plant.g;
	const std::complex<double> denominator = (q - plant.f) * (q - 1.0 + filterGain)
		+ plant.g * d * ((1.0 + filterGain) * q - (1.0 - filterGain));
	return numerator / denominator;
}


// The lag of the observer at w, in turns: -arg T / 2 pi.
double TransferLagTurns(double filterGain, double w) {
	return -std::arg(TransferAt(w, filterGain, 0.5)) / (2.0 * pi);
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
		estimator.template Retune<false>();

		double turns = 50.0 * k * 1e-4;
		turns -= std::floor(turns);
		T vd = FOCCheck::FromDouble<T>(0.3 * std::cos(2 * pi * 50 * k * 1e-4));
		T vq = FOCCheck::FromDouble<T>(0.2 * std::sin(2 * pi * 50 * k * 1e-4));
		T iAlpha = FOCCheck::FromDouble<T>(0.8 * std::cos(2 * pi * 50 * k * 1e-4));
		T iBeta = FOCCheck::FromDouble<T>(0.8 * std::sin(2 * pi * 50 * k * 1e-4));
		T compensated = estimator.template Resolve<false>(vd, vq, FOCCheck::FromDouble<T>(turns), iAlpha, iBeta);
		double lag = FOCCheck::CircularError(FOCCheck::ToDouble(compensated), FOCCheck::ToDouble(estimator.observerAngle));
		maxError = std::fmax(maxError, std::fabs(lag - TransferLagTurns(filterGain, FOCCheck::ToDouble(estimator.measure.speed) / speedRatio)));
		k += 100;
	}

	char label[128];
	std::snprintf(label, sizeof label, "SensorlessSmo lag compensation equals the transfer phase %s", name);
	FOCCheck::Report(label, maxError, bound, __LINE__);
}


// (b') The observer's transfer: the estimator fed the discrete plant with a rotating back EMF (no voltage), against T e per unit of E.
// The plant is I_k = F I_{k-1} - G c E_{k-1} in double (SensorlessSmo.h); the estimator's e after the tick is compared with T E_k, and
// the lag and |T| it stores at the speed of the run are compared with the closed form.
template<typename T>
void TransferChecks(const char* name, double phaseBound, double magnitudeBound, double pointBound) {
	Drive<T> loop;
	FOC::SensorlessEstimator<T>& estimator = EstimatorOf(loop);
	const double frequencies[] = {0.002, 0.01, 0.0191};
	const double filterGains[] = {0.1, 0.25, 0.5};
	const double emf = 0.1;
	const int ticks = 6000;
	const int window = 1000;

	double maxLag = 0;
	double maxMagnitude = 0;
	double maxPoint = 0;
	for (double w : frequencies) {
		for (double k : filterGains) {
			estimator.Reset();
			estimator.observer.Kslf = FOCCheck::FromDouble<T>(k);
			estimator.measure.speed = FOCCheck::FromDouble<T>(w * speedRatio);
			estimator.template Retune<false>();
			const std::complex<double> predicted = TransferAt(w, k, 0.5);
			const double storedLag = FOCCheck::ToDouble(estimator.lagTurns);
			const double storedMagnitude = FOCCheck::ToDouble(estimator.transferMagnitude);
			maxLag = std::fmax(maxLag, std::fabs(storedLag + std::arg(predicted) / (2.0 * pi)));
			maxMagnitude = std::fmax(maxMagnitude, std::fabs(storedMagnitude - std::abs(predicted)));

			// The discrete plant with the rotating EMF E_k = emf exp(j 2 pi w k), in double: the current of the tick from the EMF of the last.
			const TransferReference plant = PlantAt(w);
			std::complex<double> current(0.0, 0.0);
			for (int i = 0; i < ticks; i++) {
				const std::complex<double> emfPrevious = emf * std::exp(std::complex<double>(0.0, 2.0 * pi * w * (i - 1)));
				current = plant.f * current - plant.g * plant.factor * emfPrevious;
				const T iBeta = FOCCheck::FromDouble<T>(current.real());
				const T iAlpha = FOCCheck::FromDouble<T>(-current.imag());
				estimator.template Resolve<false>(T(0), T(0), T(0), iAlpha, iBeta);
				if (i >= ticks - window) {
					const typename SlidingModeObserver<T>::BackEmf e = estimator.observer.GetBackEmf();
					const std::complex<double> observed(FOCCheck::ToDouble(e.beta), -FOCCheck::ToDouble(e.alpha));
					const std::complex<double> expected = predicted * emf * std::exp(std::complex<double>(0.0, 2.0 * pi * w * i));
					maxPoint = std::fmax(maxPoint, std::abs(observed - expected));
				}
			}
		}
	}

	char label[128];
	std::snprintf(label, sizeof label, "SensorlessSmo transfer lag equals the closed form %s", name);
	FOCCheck::Report(label, maxLag, phaseBound, __LINE__);
	std::snprintf(label, sizeof label, "SensorlessSmo transfer magnitude equals the closed form %s", name);
	FOCCheck::Report(label, maxMagnitude, magnitudeBound, __LINE__);
	std::snprintf(label, sizeof label, "SensorlessSmo observer e equals T E over a rotating EMF %s", name);
	FOCCheck::Report(label, maxPoint, pointBound, __LINE__);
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

	TransferChecks<float>("float", 1e-5, 1e-5, 1e-5);
	TransferChecks<IQ<24, 64>>("IQ24", 1e-5, 1e-5, 1e-5);
	TransferChecks<double>("double", 1e-9, 1e-9, 1e-9);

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
