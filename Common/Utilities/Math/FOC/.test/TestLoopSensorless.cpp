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
#include <random>
#include <type_traits>


// Host checks of the sensorless angle (SensorlessSmo) and of its per-tick estimator (SensorlessEstimator). The motor is the maxon EC 45
// flat 251601 set (Rs 0.515 ohm, Ls 0.286 mH, flux 2.41 mWb) with the bases 24 V and 10 A, a sample rate of 10 kHz. The observer gains
// are Kslide 0.5 and E0 0.5, Kslf 0.1 (0.25 and 0.5 in the transfer checks); the converged fraction is 0.5, the speed period 40 ticks,
// the transfer table covers the speed up to 200 electrical turns per second (0.02 turn per tick) and IsConverged needs at least 10 turns
// per second.
//
// (a) The uncompensated angle is the observer's angle: the estimator's angle against a double observer of the same constants and gains,
//     fed the same quantized inputs. A float and an IQ<24, 64> differ from the double by their rounding; the bounds are the observer's
//     own (TestFOCEstimators.cpp: 1e-5 turn for float and IQ24), since the inputs are of the same size. A double estimator has no rounding
//     of its own: its bound is 1e-9 turn.
// (b) The compensation is the lag of the transfer T (SensorlessSmo.h) read from the table at the speed: the estimator's compensated angle
//     minus its uncompensated one must equal -arg T / 2 pi, computed here in double from the closed form, at w from 0.001 to 0.015 turn
//     per tick. The table is linearly interpolated, so the bound has the table's interpolation bound B (SmoExactTable::lagBound, derived
//     in the header: 3.0e-7 turn for this configuration) and, for the number type, the rounding of the entries and of the retune's
//     index and interpolation: float 1e-6 turn (the derivation: about 2e-6 rad of the transfer's phase at the entries' rounding, 3e-7 turn,
//     and the atan2 of Math/Trig.h at 5e-7 rad, 8e-8 turn: 4e-7 turn, rounded up to 1e-6), IQ24 3e-6 turn (the IQ atan2 of the observer,
//     1.15e-5 rad, 1.8e-6 turn, on top of the same), and double 1e-9 turn.
// (b') The table against the closed form, at three filter gains (0.1, 0.25 and 0.5): the lag at the speeds of the checks against
//     -arg T / 2 pi, bounded by the table's interpolation bound of that gain plus the number type's term above (1e-5 for float and IQ24,
//     1e-9 for double), and the estimator fed the discrete plant with a rotating back EMF (no voltage; I_k = F I_{k-1} - G c E_{k-1} in
//     double) against T E_k in per unit, with the same terms (1e-5 and 1e-9).
// (b'') The table's symmetry and end, exact: the lag of -w is the negation of the lag of w, zero speed gives zero lag, and a speed at or
//       above the top gives the last entry.
// (b''') The derived second-derivative bound: the largest second difference of the exact lag over the speed range (a finite-difference
//        estimate of sup |lag''|) is at most the bound the build derives (SmoExactTable::lagSecondBound).
// (c) The speed estimate on a known angle sequence. The angle advances by w0 = 0.0123 turn per tick from 0.9, across the wrap. The
//     wrapped differences telescope, so each speed period's sum is 40 w0 = 0.492 turn, with the error of the two quantized end points
//     (at most one ulp of the angle, 2^-24 in float and IQ24) and the float additions of the sum (40 additions of values at most 0.5, each
//     at most 2^-26 in float: 6e-7). Float: 2^-24 + 6e-7 + 2^-25 (the wrap's subtraction) = 7e-7, bound 1e-6 turn. IQ24: the sums are
//     exact, two LSB (2^-23 = 1.2e-7) bound. Double: 1e-12.
// (d) IsConverged needs the speed floor. A DC current of 0.1 per unit with white noise of 1e-4 per unit and no voltage is a steady
//     observer state with no rotation: the speed estimate is what the noise makes of it, and the back-EMF magnitude test is met by the
//     noise often. IsConverged must be false on every tick of the run after the observer settles (the floor is 10 turns per second, and
//     the noise's speed is far below it).
// (e) Stop and Start, and a non-finite tick, clear the readouts.

namespace {

constexpr double pi = std::numbers::pi;
constexpr int steps = 2000;
constexpr int speedRatio = 40;


constexpr FOC::SmoConfig SmoTestConfig(double filterGain) {
	return FOC::SmoConfig{
		.sampleRate = 10000.0,
		.voltageBase = 24.0,
		.currentBase = 10.0,
		.resistance = 0.515,
		.inductance = 0.286e-3,
		.slidingGain = 0.5,
		.filterGain = filterGain,
		.errorLimit = 0.5,
		.fluxLinkage = 2.41e-3,
		.convergedFraction = 0.5,
		.speedRatio = 40,
		.topElectricalSpeed = 200.0,
		.minElectricalSpeed = 10.0
	};
}


// The loops of the filter gains (in percent). Each builder is constexpr, so its table is too.
template<typename T, int Percent>
constexpr auto smoBuilder = FOC::LoopBuilder<T>().SensorlessSmo(SmoTestConfig(Percent / 100.0)).CurrentSense().VoltageMode().SinePwm();


template<typename T, int Percent>
using DriveK = FOC::Loop<+[] {
	return FOC::LoopBuilder<T>().SensorlessSmo(SmoTestConfig(Percent / 100.0)).CurrentSense().VoltageMode().SinePwm();
}>;


template<typename T>
using Drive = DriveK<T, 10>;


// The table of the loop with the filter gain of the percent, read from its builder (the loop's own configuration).
template<typename T, int Percent>
const FOC::SmoTransferTable<T>& TableOf() {
	return static_cast<const FOC::Tag::SensorlessSmo::Config<T>&>(smoBuilder<T, Percent>).table;
}


// The exact table of the build for the filter gain of the percent: the bounds of the interpolation and the minimum.
template<int Percent>
constexpr FOC::SmoExactTable ExactOf() {
	return FOC::SmoExactTable::Build(SmoTestConfig(Percent / 100.0));
}


template<typename T, typename Loop>
FOC::SensorlessEstimator<T>& EstimatorOf(Loop& loop) {
	return FOC::LoopAccess::template DataOf<FOC::Tag::SensorlessSmo>(loop).estimator;
}


// (a) The estimator's uncompensated angle against the double observer on the same inputs. The double observer takes the constants
//     and gains of the T estimator, so only the arithmetic differs.
template<typename T>
void UncompensatedChecks(const char* name, double bound) {
	Drive<T> loop;
	FOC::SensorlessEstimator<T>& estimator = EstimatorOf<T>(loop);
	const FOC::SmoTransferTable<T>& table = TableOf<T, 10>();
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

		estimator.template Resolve<false>(vd, vq, theta, iAlpha, iBeta, table);
		maxError = std::fmax(maxError, FOCCheck::CircularError(FOCCheck::ToDouble(estimator.observerAngle), reference.Get().theta));
	}

	char label[128];
	std::snprintf(label, sizeof label, "SensorlessSmo uncompensated angle equals the observer %s", name);
	FOCCheck::Report(label, maxError, bound, __LINE__);
}


// The discrete plant of the observer at the electrical frequency w (turns per tick), in double, from the configuration of the test:
// F = exp(-Rs Ts / Ls), G = Vb / (Ib Rs) (1 - F), Q = exp(j 2 pi w), c = Rs (Q - F) / ((Rs + j W Ls)(1 - F)), W = 2 pi w / Ts.
struct TransferReference {
	std::complex<double> q;
	std::complex<double> factor;
	double f = 0;
	double g = 0;
};


TransferReference PlantAt(double w) {
	const double ts = 1.0 / 10000.0;
	const double rs = 0.515;
	const double ls = 0.286e-3;
	const double ib = 10.0;
	const double vb = 24.0;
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


// (b) The compensated angle minus the uncompensated one, at a speed read from the table, against the closed form.
template<typename T>
void CompensationChecks(const char* name, double bound) {
	Drive<T> loop;
	FOC::SensorlessEstimator<T>& estimator = EstimatorOf<T>(loop);
	const FOC::SmoTransferTable<T>& table = TableOf<T, 10>();
	const double filterGain = FOCCheck::ToDouble(estimator.observer.Kslf);
	const double frequencies[] = {0.001, 0.002, 0.005, 0.010, 0.015};

	double maxError = 0;
	int k = 0;
	for (double w : frequencies) {
		// The held speed of the speed period is w ticks of turns per tick, in turns per period.
		estimator.measure.Reset();
		estimator.measure.speed = FOCCheck::FromDouble<T>(w * speedRatio);
		estimator.Retune(table);

		double turns = 50.0 * k * 1e-4;
		turns -= std::floor(turns);
		T vd = FOCCheck::FromDouble<T>(0.3 * std::cos(2 * pi * 50 * k * 1e-4));
		T vq = FOCCheck::FromDouble<T>(0.2 * std::sin(2 * pi * 50 * k * 1e-4));
		T iAlpha = FOCCheck::FromDouble<T>(0.8 * std::cos(2 * pi * 50 * k * 1e-4));
		T iBeta = FOCCheck::FromDouble<T>(0.8 * std::sin(2 * pi * 50 * k * 1e-4));
		T compensated = estimator.template Resolve<false>(vd, vq, FOCCheck::FromDouble<T>(turns), iAlpha, iBeta, table);
		double lag = FOCCheck::CircularError(FOCCheck::ToDouble(compensated), FOCCheck::ToDouble(estimator.observerAngle));
		maxError = std::fmax(maxError, std::fabs(lag - TransferLagTurns(filterGain, FOCCheck::ToDouble(estimator.measure.speed) / speedRatio)));
		k += 100;
	}

	char label[128];
	std::snprintf(label, sizeof label, "SensorlessSmo lag compensation equals the transfer phase %s", name);
	FOCCheck::Report(label, maxError, bound, __LINE__);
}


// (b') The table against the closed form at a filter gain of the percent, and the estimator over a rotating EMF against T.
template<typename T, int Percent>
void TransferChecks(const char* name, double extra) {
	DriveK<T, Percent> loop;
	FOC::SensorlessEstimator<T>& estimator = EstimatorOf<T>(loop);
	const FOC::SmoTransferTable<T>& table = TableOf<T, Percent>();
	const double filterGain = Percent / 100.0;
	const double lagBound = ExactOf<Percent>().lagBound + extra;
	const double frequencies[] = {0.002, 0.01, 0.0191};
	const double emf = 0.1;
	const int ticks = 6000;
	const int window = 1000;

	double maxLag = 0;
	double maxPoint = 0;
	for (double w : frequencies) {
		estimator.Reset();
		estimator.measure.speed = FOCCheck::FromDouble<T>(w * speedRatio);
		estimator.Retune(table);
		const std::complex<double> predicted = TransferAt(w, filterGain, 0.5);
		maxLag = std::fmax(maxLag, std::fabs(FOCCheck::ToDouble(estimator.lagTurns) + std::arg(predicted) / (2.0 * pi)));

		// The discrete plant with the rotating EMF E_k = emf exp(j 2 pi w k), in double: the current of the tick from the EMF of the last.
		const TransferReference plant = PlantAt(w);
		std::complex<double> current(0.0, 0.0);
		estimator.Reset();
		for (int i = 0; i < ticks; i++) {
			const std::complex<double> emfPrevious = emf * std::exp(std::complex<double>(0.0, 2.0 * pi * w * (i - 1)));
			current = plant.f * current - plant.g * plant.factor * emfPrevious;
			const T iBeta = FOCCheck::FromDouble<T>(current.real());
			const T iAlpha = FOCCheck::FromDouble<T>(-current.imag());
			estimator.template Resolve<false>(T(0), T(0), T(0), iAlpha, iBeta, table);
			if (i >= ticks - window) {
				const typename SlidingModeObserver<T>::BackEmf e = estimator.observer.GetBackEmf();
				const std::complex<double> observed(FOCCheck::ToDouble(e.beta), -FOCCheck::ToDouble(e.alpha));
				const std::complex<double> expected = predicted * emf * std::exp(std::complex<double>(0.0, 2.0 * pi * w * i));
				maxPoint = std::fmax(maxPoint, std::abs(observed - expected));
			}
		}
	}

	char label[160];
	std::snprintf(label, sizeof label, "SensorlessSmo table lag equals the closed form, K %.2f %s", filterGain, name);
	FOCCheck::Report(label, maxLag, lagBound, __LINE__);
	std::snprintf(label, sizeof label, "SensorlessSmo observer e equals T E over a rotating EMF, K %.2f %s", filterGain, name);
	FOCCheck::Report(label, maxPoint, extra, __LINE__);
}


// (b'') The table's symmetry and end, exact: the lag of -w is the negation of the lag of w, zero speed gives zero lag, and a speed at or
//       above the top gives the last entry.
template<typename T>
void TableChecks(const char* name) {
	Drive<T> loop;
	FOC::SensorlessEstimator<T>& estimator = EstimatorOf<T>(loop);
	const FOC::SmoTransferTable<T>& table = TableOf<T, 10>();
	bool oddLag = true;
	for (double w : {0.0005, 0.004, 0.0123, 0.019}) {
		estimator.measure.Reset();
		estimator.measure.speed = FOCCheck::FromDouble<T>(w * speedRatio);
		estimator.Retune(table);
		const T positiveLag = estimator.lagTurns;
		estimator.measure.Reset();
		estimator.measure.speed = FOCCheck::FromDouble<T>(-w * speedRatio);
		estimator.Retune(table);
		oddLag = oddLag && estimator.lagTurns == -positiveLag;
	}
	char label[128];
	std::snprintf(label, sizeof label, "SensorlessSmo the lag is odd in the speed %s", name);
	FOCCheck::Expect(oddLag, label, __LINE__);

	estimator.measure.Reset();
	estimator.Retune(table);
	std::snprintf(label, sizeof label, "SensorlessSmo zero speed gives zero lag %s", name);
	FOCCheck::Expect(estimator.lagTurns == T(0), label, __LINE__);

	estimator.measure.Reset();
	estimator.measure.speed = FOCCheck::FromDouble<T>(0.5 * speedRatio);
	estimator.Retune(table);
	std::snprintf(label, sizeof label, "SensorlessSmo a speed above the top holds the last entry %s", name);
	FOCCheck::Expect(estimator.lagTurns == table.lag[FOC::transferTableSteps], label, __LINE__);
}


// (b''') The derived second-derivative bound against a finite-difference estimate of the largest |lag''| of the exact lag over the range.
void SecondBoundChecks() {
	const FOC::SmoExactTable exact = ExactOf<10>();
	const double top = exact.topTurnsPerTick;
	const double step = 1e-6;
	double largest = 0.0;
	for (int i = 1; i < 4000; i++) {
		const double w = top * static_cast<double>(i) / 4000.0;
		const double second = (FOC::SmoExactTable::LagAt(SmoTestConfig(0.1), w + step)
			- 2.0 * FOC::SmoExactTable::LagAt(SmoTestConfig(0.1), w)
			+ FOC::SmoExactTable::LagAt(SmoTestConfig(0.1), w - step)) / (step * step);
		largest = std::fmax(largest, std::fabs(second));
	}
	char label[128];
	std::snprintf(label, sizeof label, "SensorlessSmo the derived bound on |lag''| holds over the range (%.4g)", exact.lagSecondBound);
	FOCCheck::Expect(largest <= exact.lagSecondBound, label, __LINE__);
	std::printf("SensorlessSmo finite-difference |lag''| %.4g against the derived bound %.4g\n", largest, exact.lagSecondBound);
	// The bound is tight: the derived supremum is at most twice the finite-difference estimate (the old sum of per-factor maxima was 3.5
	// times it for this configuration, and about 200 times for the closed-loop configuration).
	std::snprintf(label, sizeof label, "SensorlessSmo the derived bound on |lag''| is within twice the estimate (ratio %.3g)",
		exact.lagSecondBound / largest);
	FOCCheck::Report(label, exact.lagSecondBound / largest, 2.0, __LINE__);
}


// (c) The speed estimate on a known angle sequence, across the wrap, against its exact value.
template<typename T>
void SpeedChecks(const char* name, double bound) {
	Drive<T> loop;
	FOC::SensorlessEstimator<T>& estimator = EstimatorOf<T>(loop);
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


// (d) A DC current with white noise and no voltage: the observer is at rest, and IsConverged must be false on every tick after it settles.
template<typename T>
void SpeedFloorChecks(const char* name) {
	Drive<T> loop;
	FOC::SensorlessEstimator<T>& estimator = EstimatorOf<T>(loop);
	const FOC::SmoTransferTable<T>& table = TableOf<T, 10>();
	std::mt19937 generator(12345);
	std::normal_distribution<double> gauss(0.0, 1e-4);
	long convergedTicks = 0;
	for (int k = 0; k < 20000; k++) {
		const double dc = 0.1;
		const T iAlpha = FOCCheck::FromDouble<T>(dc + gauss(generator));
		const T iBeta = FOCCheck::FromDouble<T>(gauss(generator));
		estimator.template Resolve<false>(T(0), T(0), T(0), iAlpha, iBeta, table);
		if (k >= 2000 && estimator.IsConverged()) {
			convergedTicks++;
		}
	}
	char label[128];
	std::snprintf(label, sizeof label, "SensorlessSmo IsConverged is false at rest (DC current with noise) %s", name);
	FOCCheck::Expect(convergedTicks == 0, label, __LINE__);
}


// The minimum of |T| of the table is the least of the sampled values: it is at most the closed form at the table's grid.
template<typename T>
void MinimumChecks(const char* name) {
	const FOC::SmoTransferTable<T>& table = TableOf<T, 10>();
	bool below = true;
	const double top = FOCCheck::ToDouble(table.topTurnsPerTick);
	for (int i = 0; i <= 200; i++) {
		const double w = top * static_cast<double>(i) / 200.0;
		below = below && FOCCheck::ToDouble(table.minimumMagnitude) <= std::abs(TransferAt(w, 0.1, 0.5)) + 1e-9;
	}
	char label[128];
	std::snprintf(label, sizeof label, "SensorlessSmo the minimum |T| is at most |T| on the range %s", name);
	FOCCheck::Expect(below, label, __LINE__);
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


// The configuration of a table with the given top speed (electrical turns per second), for the index checks.
constexpr FOC::SmoConfig EdgeConfig(double topSpeed) {
	return FOC::SmoConfig{
		.sampleRate = 20000.0,
		.voltageBase = 24.0,
		.currentBase = 10.0,
		.resistance = 0.515,
		.inductance = 0.286e-3,
		.slidingGain = 0.5,
		.filterGain = 0.25,
		.errorLimit = 0.5,
		.fluxLinkage = 2.41e-3,
		.convergedFraction = 0.5,
		.speedRatio = 40,
		.topElectricalSpeed = topSpeed,
		.minElectricalSpeed = topSpeed / 2.0
	};
}


// The loop of a table with the top of TopMilli / 1000 electrical turns per second, and its table.
template<typename T, int TopMilli>
// The edge table with a speed window of 10 ticks: an IQ28 holds 8, and a window of 40 ticks needs 20 (half a turn per tick each).
constexpr FOC::SmoConfig EdgeTenConfig(double topSpeed) {
	FOC::SmoConfig config = EdgeConfig(topSpeed);
	config.speedRatio = 10;
	return config;
}


template<typename T, int TopMilli>
constexpr auto edgeBuilder = FOC::LoopBuilder<T>().SensorlessSmo(EdgeTenConfig<T, TopMilli>(TopMilli / 1000.0)).CurrentSense().VoltageMode().SinePwm();


// Records one rate's cell: whether the index is below the number of intervals, and whether the fraction is in [0, 1].
template<typename T>
void CheckCell(const FOC::SmoTransferTable<T>& table, T rate, bool& indexInRange, bool& fractionInRange) {
	uint32 index = 0;
	T fraction = T(0);
	FOC::SensorlessEstimator<T>::Locate(table, rate, index, fraction);
	indexInRange = indexInRange && index < FOC::transferTableSteps;
	fractionInRange = fractionInRange && fraction >= T(0) && fraction <= T(1);
}


// (f) The retune's cell at the rates just below the top, and at each cell edge and its representable neighbour below. The index must
//     be below the number of intervals and the fraction in [0, 1]: a rate just below the top can scale to exactly the number of intervals
//     (float and double at a top of 1.15 turn per second at 20 kHz), and the lower entry then has to be the last interval.
template<typename T, int TopMilli>
void IndexChecks(const char* name) {
	const FOC::SmoTransferTable<T>& table = static_cast<const FOC::Tag::SensorlessSmo::Config<T>&>(edgeBuilder<T, TopMilli>).table;
	bool indexInRange = true;
	bool fractionInRange = true;

	T below = table.topTurnsPerTick;
	if constexpr (IQType<T>) {
		below = T::FromRaw(table.topTurnsPerTick.raw - 1);
	} else {
		below = std::nextafter(table.topTurnsPerTick, T(0));
	}
	CheckCell<T>(table, below, indexInRange, fractionInRange);

	const double top = FOCCheck::ToDouble(table.topTurnsPerTick);
	for (uint32 i = 1; i <= FOC::transferTableSteps; i++) {
		const T edge = FOC::RoundOnce<T>(top * static_cast<double>(i) / static_cast<double>(FOC::transferTableSteps));
		T neighbour = edge;
		if constexpr (IQType<T>) {
			neighbour = T::FromRaw(edge.raw - 1);
		} else {
			neighbour = std::nextafter(edge, T(0));
		}
		CheckCell<T>(table, edge, indexInRange, fractionInRange);
		CheckCell<T>(table, neighbour, indexInRange, fractionInRange);
	}

	char label[128];
	std::snprintf(label, sizeof label, "SensorlessSmo the retune index stays below the number of intervals %s", name);
	FOCCheck::Expect(indexInRange, label, __LINE__);
	std::snprintf(label, sizeof label, "SensorlessSmo the retune fraction stays in [0, 1] %s", name);
	FOCCheck::Expect(fractionInRange, label, __LINE__);
}


// (g) The retune's cell at the middle of each interval: the index must be that interval and the fraction one half. The index scale is
//     the rate times the reciprocal of the top, times the number of intervals, so the scaled value is at most the number of intervals;
//     for an IQ<Q> the range is 2^(31-Q) and the product with the number of intervals overflows it above that rate, so the check
//     needs the cell itself, not only that the index is below the count. The fraction bound: each rate is rounded once to the grid
//     (a quantum of 2^-Q in an IQ, 2^-24 relative in a float), which moves the scaled value by N times that over the top, and the
//     product is rounded once more: 2 N 2^-Q / top for an IQ, N 2^-23 for a float, and 1e-9 for a double.
// The speed window is 10 ticks here: a window of 40 ticks is beyond the range of an IQ28 (8).
constexpr FOC::SmoConfig LocateConfig(double topSpeed) {
	FOC::SmoConfig config = EdgeConfig(topSpeed);
	config.speedRatio = 10;
	return config;
}


template<typename T, int TopMilli>
constexpr auto locateBuilder = FOC::LoopBuilder<T>().SensorlessSmo(LocateConfig(TopMilli / 1000.0)).CurrentSense().VoltageMode().SinePwm();


// The cell checks of a table with the given top (turns per tick), its reciprocal and the bound (the same derivation as above).
template<typename T>
void LocateBody(const FOC::SmoTransferTable<T>& table, const char* name) {
	const double top = FOCCheck::ToDouble(table.topTurnsPerTick);
	const double steps = static_cast<double>(FOC::transferTableSteps);
	double bound = 1e-9;
	if constexpr (IQType<T>) {
		bound = 2.0 * steps * std::pow(2.0, -static_cast<double>(T::q)) / top + 1e-9;
	} else if constexpr (std::is_same_v<T, float>) {
		bound = steps * std::pow(2.0, -23.0);
	}
	double worstFraction = 0.0;
	bool indexRight = true;
	for (uint32 k = 0; k < FOC::transferTableSteps; k++) {
		const T rate = FOC::RoundOnce<T>(top * (static_cast<double>(k) + 0.5) / steps);
		uint32 index = 0;
		T fraction = T(0);
		FOC::SensorlessEstimator<T>::Locate(table, rate, index, fraction);
		indexRight = indexRight && index == k;
		worstFraction = std::fmax(worstFraction, std::fabs(FOCCheck::ToDouble(fraction) - 0.5));
	}
	char label[160];
	std::snprintf(label, sizeof label, "SensorlessSmo the retune's cell is the interval of the rate %s", name);
	FOCCheck::Expect(indexRight, label, __LINE__);
	std::snprintf(label, sizeof label, "SensorlessSmo the retune's fraction is one half at the middle of each interval %s", name);
	FOCCheck::Report(label, worstFraction, bound, __LINE__);
}


// The builder's table (a loop that the builder accepts: its interpolation bound is within the accuracy).
template<typename T, int TopMilli>
void LocateChecks(const char* name) {
	LocateBody<T>(static_cast<const FOC::Tag::SensorlessSmo::Config<T>&>(locateBuilder<T, TopMilli>).table, name);
}


// (R) The reciprocal of the top is the reciprocal of the top the table stores: its product with the stored top is 1 within the rounding of
// the reciprocal alone. The bound, derived from the stored form: the float's reciprocal is rounded once, at most 2^-24 relative; an IQ<Q> in
// the in-type form is rounded once to 2^-Q, so 2^-(Q+1) over the reciprocal; the raw form holds an integer, so 0.5 over its value; a double
// is 2^-52. A reciprocal taken from the exact top would also carry the rounding of the top, which is larger than these bounds for an IQ.
template<typename T>
double StoredValue(T value) {
	if constexpr (IQType<T>) {
		return static_cast<double>(value.raw) / static_cast<double>(T::one);
	} else {
		return static_cast<double>(value);
	}
}


template<typename T>
void ReciprocalChecks(const char* name) {
	const FOC::SmoTransferTable<T>& table = TableOf<T, 10>();
	const double top = StoredValue(table.topTurnsPerTick);
	double reciprocal = 0.0;
	double bound = 0.0;
	if constexpr (FOC::LocateInType<T>()) {
		reciprocal = StoredValue(table.reciprocal.value);
		if constexpr (IQType<T>) {
			bound = 0.5 / static_cast<double>(T::one) / reciprocal;
		} else if constexpr (std::is_same_v<T, float>) {
			bound = std::ldexp(1.0, -24);
		} else {
			bound = std::ldexp(1.0, -52);
		}
	} else {
		const double value = static_cast<double>(table.reciprocal.value);
		reciprocal = value / std::ldexp(1.0, static_cast<int>(table.reciprocal.shift));
		bound = 0.5 / value;
	}
	char label[200];
	std::snprintf(label, sizeof label, "%s the reciprocal of the stored top is one within its own rounding (product %.10f)", name,
		reciprocal * top);
	FOCCheck::Report(label, std::fabs(reciprocal * top - 1.0), bound, __LINE__);
}


int main() {
	ReciprocalChecks<float>("float");
	ReciprocalChecks<double>("double");
	ReciprocalChecks<IQ<24, 64>>("IQ24");
	ReciprocalChecks<IQ<26, 64>>("IQ26");
	LocateChecks<IQ<26, 64>, 1000000>("IQ26, top 1000 turn/s");
	LocateChecks<IQ<28, 64>, 1000000>("IQ28, top 1000 turn/s");
	LocateChecks<IQ<24, 64>, 160000>("IQ24, top 160 turn/s");
	LocateChecks<float, 1150>("float, top 1.15 turn/s");
	IndexChecks<float, 1150>("float, top 1.15 turn/s");
	IndexChecks<double, 1150>("double, top 1.15 turn/s");
	IndexChecks<IQ<24, 64>, 160000>("IQ24, top 160 turn/s");
	IndexChecks<IQ<26, 64>, 1000000>("IQ26, top 1000 turn/s");
	IndexChecks<IQ<28, 64>, 1000000>("IQ28, top 1000 turn/s");
	UncompensatedChecks<float>("float", 1e-5);
	UncompensatedChecks<IQ<24, 64>>("IQ24", 1e-5);
	UncompensatedChecks<double>("double", 1e-9);

	const double tableBound = ExactOf<10>().lagBound;
	CompensationChecks<float>("float", 1e-6 + tableBound);
	CompensationChecks<IQ<24, 64>>("IQ24", 3e-6 + tableBound);
	CompensationChecks<double>("double", 1e-9 + tableBound);

	TransferChecks<float, 10>("float", 1e-5);
	TransferChecks<float, 25>("float", 1e-5);
	TransferChecks<float, 50>("float", 1e-5);
	TransferChecks<IQ<24, 64>, 10>("IQ24", 1e-5);
	TransferChecks<IQ<24, 64>, 25>("IQ24", 1e-5);
	TransferChecks<IQ<24, 64>, 50>("IQ24", 1e-5);
	TransferChecks<double, 10>("double", 1e-9);
	TransferChecks<double, 25>("double", 1e-9);
	TransferChecks<double, 50>("double", 1e-9);

	TableChecks<float>("float");
	TableChecks<IQ<24, 64>>("IQ24");
	TableChecks<double>("double");
	MinimumChecks<float>("float");
	MinimumChecks<double>("double");
	SecondBoundChecks();

	SpeedChecks<float>("float", 1e-6);
	SpeedChecks<IQ<24, 64>>("IQ24", 1.2e-7);
	SpeedChecks<double>("double", 1e-12);

	SpeedFloorChecks<float>("float");
	SpeedFloorChecks<double>("double");
	SpeedFloorChecks<IQ<24, 64>>("IQ24");

	ClearChecks<float>("float");
	ClearChecks<double>("double");
	ClearChecks<IQ<24, 64>>("IQ24");
	HaltChecks<float>("float");
	HaltChecks<double>("double");

	return FOCCheck::Finish();
}
