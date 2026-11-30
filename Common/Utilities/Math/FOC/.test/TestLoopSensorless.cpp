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
// observer gains are Kslide 0.5 and E0 0.5, Kslf 0.1 (0.25 and 0.5 in the transfer checks); psi is 0.001 Wb, the converged fraction 0.5,
// the speed period 40 ticks, and the transfer table covers the speed up to 200 electrical turns per second (0.02 turn per tick).
//
// (a) The uncompensated angle is the observer's angle. Each run feeds the same quantized inputs to the module's estimator and to a
//     double observer of the same constants and gains, the voltage through InversePark. A float and an IQ<24, 64> differ from the
//     double by their rounding; the bounds are the observer's own (TestFOCEstimators.cpp: 1e-5 turn for float and IQ24), since the
//     inputs are of the same size. A double estimator has no rounding of its own: its bound is 1e-9 turn.
// (b) The compensation is the lag of the transfer T (SensorlessSmo.h), read from the table at the speed: the estimator's compensated
//     angle minus its uncompensated one must equal -arg T / 2 pi, computed here in double from the closed form, at w from 0.001 to 0.015
//     turn per tick. The table is interpolated, so its error is a term of the bound: B, the table's interpolation bound of the build
//     (SmoExactTable::lagBound, 2.288e-5 turn for this configuration). The bound is B plus the number type's term: float 1e-6 turn
//     (the derivation gives about 4e-7: the retune is an index and an interpolation of rounded entries, with about one rounding of
//     2^-24 per entry, which is 6e-8 turn, and the table entries are the closed form rounded once), IQ24 3e-6 turn, double 1e-9 turn.
// (b') The transfer itself: the table's lag and |T| at the speed against the closed form, for three filter gains (0.1, 0.25 and 0.5),
//     and the estimator fed the discrete plant with a rotating back EMF (no voltage, the plant I_k = F I_{k-1} - G c E_{k-1} in double)
//     against T E_k. The bounds are the table's interpolation bound of that gain (SmoExactTable::lagBound and magnitudeBound) plus the
//     number type's term: 1e-5 for float and IQ24, 1e-9 for double (the observer's class of TestFOCEstimators.cpp, and the rounding of
//     the entries).
// (b'') The table's symmetry and its end: the lag is odd in the speed (a negative speed gives the negated lag, bit for bit), the
//     magnitude is even, zero speed gives zero lag, and a speed at or above the top gives the last entry.
// (c) The speed estimate on a known angle sequence. The angle advances by w0 = 0.0123 turn per tick from 0.9, across the wrap. The
//     wrapped differences telescope, so each speed period's sum is 40 w0 = 0.492 turn, with the error of the two quantized end
//     points (at most one ulp of the angle, 2^-24 in float and IQ24) and the float additions of the sum (40 additions of values at most
//     0.5, each at most 2^-26 in float: 6e-7). Float: 2^-24 + 6e-7 + 2^-25 (the wrap's subtraction) = 7e-7, bound 1e-6 turn. IQ24: the sums
//     are exact, two LSB (2^-23 = 1.2e-7) bound. Double: 1e-12.
// (d) The readouts are cleared by Stop and Start, and by a non-finite tick (Halt); the run-time gain setters do not exist (the table
//     depends on the gains, so the gains are build-time values).

namespace {

constexpr double pi = std::numbers::pi;
constexpr int steps = 2000;
constexpr int speedRatio = 40;


constexpr FOC::SmoConfig SmoTestConfig(double filterGain) {
	return FOC::SmoConfig{
		.sampleRate = 10000.0,
		.voltageBase = 1.0,
		.currentBase = 4.0 / 311.0,
		.resistance = 2.0,
		.inductance = 0.2,
		.slidingGain = 0.5,
		.filterGain = filterGain,
		.errorLimit = 0.5,
		.fluxLinkage = 0.001,
		.convergedFraction = 0.5,
		.speedRatio = 40,
		.topElectricalSpeed = 200.0
	};
}


// The loops of the three filter gains (in percent), and the builders they are made of: a builder is constexpr, so its table is too.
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


// The table's interpolation bound of the filter gain of the percent (the lag and the magnitude), from the exact table of the build.
template<int Percent>
constexpr FOC::SmoExactTable ExactOf() {
	return FOC::SmoExactTable::Build(SmoTestConfig(Percent / 100.0));
}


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


// The motor and the observer of the unit checks, in double, from the values of the configuration: F, G and the plant's factor c.
struct TransferReference {
	std::complex<double> q;
	std::complex<double> factor;
	double f = 0;
	double g = 0;
};


// The discrete plant of the observer at the electrical frequency w (turns per tick), in double: F = exp(-Rs Ts / Ls),
// G = Vb / (Ib Rs) (1 - F), Q = exp(j 2 pi w), c = Rs (Q - F) / ((Rs + j W Ls)(1 - F)) with W = 2 pi w / Ts.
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


// (b) The compensated angle minus the uncompensated one, at a speed read from the table, against the closed form.
template<typename T>
void CompensationChecks(const char* name, double bound) {
	Drive<T> loop;
	FOC::SensorlessEstimator<T>& estimator = EstimatorOf(loop);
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


// (b') The table against the closed form at three filter gains, and the estimator over a rotating EMF against T.
template<typename T, int Percent>
void TransferChecks(const char* name, double extra) {
	DriveK<T, Percent> loop;
	FOC::SensorlessEstimator<T>& estimator = EstimatorOf(loop);
	const FOC::SmoTransferTable<T>& table = TableOf<T, Percent>();
	const double filterGain = Percent / 100.0;
	const double lagBound = ExactOf<Percent>().lagBound + extra;
	const double magnitudeBound = ExactOf<Percent>().magnitudeBound + extra;
	const double frequencies[] = {0.002, 0.01, 0.0191};
	const double emf = 0.1;
	const int ticks = 6000;
	const int window = 1000;

	double maxLag = 0;
	double maxMagnitude = 0;
	double maxPoint = 0;
	for (double w : frequencies) {
		estimator.Reset();
		estimator.measure.speed = FOCCheck::FromDouble<T>(w * speedRatio);
		estimator.Retune(table);
		const std::complex<double> predicted = TransferAt(w, filterGain, 0.5);
		maxLag = std::fmax(maxLag, std::fabs(FOCCheck::ToDouble(estimator.lagTurns) + std::arg(predicted) / (2.0 * pi)));
		maxMagnitude = std::fmax(maxMagnitude, std::fabs(FOCCheck::ToDouble(estimator.transferMagnitude) - std::abs(predicted)));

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
	std::snprintf(label, sizeof label, "SensorlessSmo table magnitude equals the closed form, K %.2f %s", filterGain, name);
	FOCCheck::Report(label, maxMagnitude, magnitudeBound, __LINE__);
	std::snprintf(label, sizeof label, "SensorlessSmo observer e equals T E over a rotating EMF, K %.2f %s", filterGain, name);
	FOCCheck::Report(label, maxPoint, extra, __LINE__);
}


// (b'') The table's symmetry and end, exact: the lag of -w is the negation of the lag of w, the magnitudes are equal, zero speed gives zero
//       lag, and a speed at or above the top gives the last entry.
template<typename T>
void TableChecks(const char* name) {
	Drive<T> loop;
	FOC::SensorlessEstimator<T>& estimator = EstimatorOf(loop);
	const FOC::SmoTransferTable<T>& table = TableOf<T, 10>();
	bool oddLag = true;
	bool evenMagnitude = true;
	for (double w : {0.0005, 0.004, 0.0123, 0.019}) {
		estimator.measure.Reset();
		estimator.measure.speed = FOCCheck::FromDouble<T>(w * speedRatio);
		estimator.Retune(table);
		const T positiveLag = estimator.lagTurns;
		const T positiveMagnitude = estimator.transferMagnitude;
		estimator.measure.Reset();
		estimator.measure.speed = FOCCheck::FromDouble<T>(-w * speedRatio);
		estimator.Retune(table);
		oddLag = oddLag && estimator.lagTurns == -positiveLag;
		evenMagnitude = evenMagnitude && estimator.transferMagnitude == positiveMagnitude;
	}
	char label[128];
	std::snprintf(label, sizeof label, "SensorlessSmo the lag is odd in the speed %s", name);
	FOCCheck::Expect(oddLag, label, __LINE__);
	std::snprintf(label, sizeof label, "SensorlessSmo the magnitude is even in the speed %s", name);
	FOCCheck::Expect(evenMagnitude, label, __LINE__);

	estimator.measure.Reset();
	estimator.Retune(table);
	std::snprintf(label, sizeof label, "SensorlessSmo zero speed gives zero lag %s", name);
	FOCCheck::Expect(estimator.lagTurns == T(0), label, __LINE__);

	estimator.measure.Reset();
	estimator.measure.speed = FOCCheck::FromDouble<T>(0.5 * speedRatio);
	estimator.Retune(table);
	std::snprintf(label, sizeof label, "SensorlessSmo a speed above the top holds the last entry %s", name);
	FOCCheck::Expect(estimator.lagTurns == table.lag[FOC::transferTableSteps]
		&& estimator.transferMagnitude == table.magnitude[FOC::transferTableSteps], label, __LINE__);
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


// (d) Stop and Start, and a non-finite tick, clear the readouts; the state is non-zero before them.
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

	const double tableLag = ExactOf<10>().lagBound;
	CompensationChecks<float>("float", 1e-6 + tableLag);
	CompensationChecks<IQ<24, 64>>("IQ24", 3e-6 + tableLag);
	CompensationChecks<double>("double", 1e-9 + tableLag);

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

	SpeedChecks<float>("float", 1e-6);
	SpeedChecks<IQ<24, 64>>("IQ24", 1.2e-7);
	SpeedChecks<double>("double", 1e-12);

	ClearChecks<float>("float");
	ClearChecks<double>("double");
	ClearChecks<IQ<24, 64>>("IQ24");
	HaltChecks<float>("float");
	HaltChecks<double>("double");

	return FOCCheck::Finish();
}
