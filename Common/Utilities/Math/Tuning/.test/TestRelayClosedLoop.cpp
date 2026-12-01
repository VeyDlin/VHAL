#include <VHAL.h>
#include <Utilities/Math/Signal/DelayLine.h>
#include <Utilities/Math/Tuning/Relay/RelayTuner.h>
#include <VhalCheck.h>
#include <cmath>
#include <numbers>


// Host tests of the relay tuner in a closed loop: the sampled first-order thermal plant K e^{-theta s} / (tau s + 1), zero-order held at
// the tick Ts = 1, with a transport delay of L = 5 ticks in the actuation path. The delay is a DelayLine of the test, outside the plant.
//
// The plant, derived. The zero-order hold of the first-order lag gives y[k+1] = alpha y[k] + beta u[k - L], with alpha = exp(-Ts / tau)
// and beta = K (1 - alpha). The command of tick k reaches the output at tick k + L + 1, so the loop has an effective delay of L + 1 ticks.
// The relay sees the error -y, as the tuner expects a setpoint minus the process: its command is high while the error is above the
// hysteresis, and the plant has the sign that makes the loop negative feedback.
//
// The reference is the exact periodic orbit of the sampled loop, found in double. The rise measurement x of a cycle determines the next
// rise: the map R(x) is the measurement at the next rise, with the relay high and the delay line holding the low command. The orbit is a
// fixed point of R. The bisection looks for a sign change of R(x) - x on [-0.3, -0.02], where R(-0.3) > -0.3 and R(-0.02) < -0.02 are
// checked first, and the fixed point is verified by one more cycle: |R(x) - x| is at most 1e-12, and the period is an integer. This is
// a bisection on a discrete map, so the orbit is exact as the sampled loop has it, and the fixed point is not a model.
//
// The describing-function estimate, for comparison, is the frequency where the phase of K e^{-(L + 1) s} / (tau s + 1) is -pi, found by
// bisection in double: atan(20 w) + 6 w = pi, w about 0.29, which gives a period of about 21.6 ticks. The orbit's period is an integer
// count of ticks, the number of ticks between two rises on the orbit, and the switch times are sampled. The check is that it lies within
// one tick of the estimate. That window is a requirement from the sampling of the switch, not a derived value of the count.
//
// The period expected from the tuner is the orbit's own count, found above and not taken from a constant. The contraction of the rise
// map at the orbit, lambda = R'(x*), is a property of the map: a central difference of R at x* gives it. After Settle cycles the
// deviation from the orbit is at most lambda^Settle times the first deviation, which is at most one in the measurement's unit, so the
// check is lambda^30 <= 1e-13. The tuner's bounds are: the period, the integer count in ticks at the rate of 1 Hz: 1e-9; the gain,
// against 4 d / (pi A*) with A* the orbit's amplitude: 1e-9 relative; the quality, the spread of the cycles on the orbit: 1e-9.


namespace {


constexpr double timeConstant = 20.0;
constexpr double plantGain = 1.0;
constexpr double samplePeriod = 1.0;
constexpr int transportDelay = 5;
constexpr double relayAmplitude = 1.0;
constexpr double relayHysteresis = 0.02;
constexpr double pi = std::numbers::pi;
constexpr double orbitLow = -0.3;
constexpr double orbitHigh = -0.02;
constexpr double residualBound = 1e-12;


const double alpha = std::exp(-samplePeriod / timeConstant);
const double beta = plantGain * (1.0 - alpha);


// The tick is one second, so the rate is 1 Hz and the period in seconds equals the count in ticks.
using Tuner = Tuning::RelayTuner<+[] {
	return Tuning::RelayTunerBuilder<double>()
		.Relay(relayAmplitude, relayHysteresis, 0.0)
		.Measure(3, 30)
		.Timeout(2000)
		.FixedRate(1.0);
}>;


// One tick of the sampled plant: the output after the command that the delay line holds transportDelay ticks old, and the command is
// pushed for the ticks after it.
double PlantStep(double output, Signal::DelayLine<double, 8>& line, double command) {
	const double delayed = line.Delayed(static_cast<std::size_t>(transportDelay));
	line.Push(command);
	return alpha * output + beta * delayed;
}


// From a rise with measurement rise: the relay is high, and the delay line holds the low command. Returns the measurement at the next
// rise, with the period in ticks and the amplitude of the cycle (half the spread of the measurements in the cycle).
double NextRise(double rise, int& period, double& amplitude) {
	Signal::DelayLine<double, 8> line;
	for (int i = 0; i < 8; i = i + 1) {
		line.Push(-relayAmplitude);
	}

	bool high = true;
	double y = PlantStep(rise, line, relayAmplitude);
	double maxValue = rise;
	double minValue = rise;
	for (int k = 1; k < 100000; k = k + 1) {
		const double error = -y;
		if (high && error < -relayHysteresis) {
			high = false;
		} else if (!high && error > relayHysteresis) {
			period = k;
			amplitude = 0.5 * (maxValue - minValue);
			return y;
		}

		if (y > maxValue) {
			maxValue = y;
		}
		if (y < minValue) {
			minValue = y;
		}
		y = PlantStep(y, line, high ? relayAmplitude : -relayAmplitude);
	}
	period = -1;
	amplitude = 0.0;
	return 0.0;
}


// The fixed point of the rise map by bisection in double, on the bracket checked before the search.
double OrbitRise(int& period, double& amplitude, double& residual) {
	int scratchPeriod = 0;
	double scratchAmplitude = 0.0;
	double low = orbitLow;
	double high = orbitHigh;
	VHAL_CHECK(NextRise(low, scratchPeriod, scratchAmplitude) - low > 0.0);
	VHAL_CHECK(NextRise(high, scratchPeriod, scratchAmplitude) - high < 0.0);
	for (int iteration = 0; iteration < 200; iteration = iteration + 1) {
		const double middle = 0.5 * (low + high);
		const double next = NextRise(middle, scratchPeriod, scratchAmplitude);
		if (next - middle > 0.0) {
			low = middle;
		} else {
			high = middle;
		}
	}

	const double rise = 0.5 * (low + high);
	const double next = NextRise(rise, period, amplitude);
	residual = next - rise;
	return rise;
}


// The describing-function ultimate period of the loop's effective delay (transport delay plus one tick), by bisection in double.
double DescribingPeriod() {
	const double effectiveDelay = static_cast<double>(transportDelay) + 1.0;
	double low = 1e-6;
	double high = 1.0;
	for (int iteration = 0; iteration < 200; iteration = iteration + 1) {
		const double middle = 0.5 * (low + high);
		const double phase = std::atan(middle * timeConstant) + middle * effectiveDelay * samplePeriod - pi;
		if (phase < 0.0) {
			low = middle;
		} else {
			high = middle;
		}
	}
	return 2.0 * pi / (0.5 * (low + high));
}


}


int main() {
	int orbitPeriod = 0;
	double orbitAmplitude = 0.0;
	double residual = 0.0;
	const double orbitRise = OrbitRise(orbitPeriod, orbitAmplitude, residual);
	VHAL_CHECK(std::fabs(residual) <= residualBound);
	VHAL_CHECK(std::fabs(static_cast<double>(orbitPeriod) - DescribingPeriod()) <= 1.0);

	// The contraction of the rise map at the orbit, by a central difference of the map: the settled cycles reach the orbit at this rate.
	const double slopeStep = 1e-7;
	int slopePeriod = 0;
	double slopeAmplitude = 0.0;
	const double slope = (NextRise(orbitRise + slopeStep, slopePeriod, slopeAmplitude) -
		NextRise(orbitRise - slopeStep, slopePeriod, slopeAmplitude)) / (2.0 * slopeStep);
	VHAL_CHECK(slopePeriod == orbitPeriod);
	VHAL_CHECK(std::pow(std::fabs(slope), 30.0) <= 1e-13);

	// The tuner in the closed loop, from rest.
	Tuner tuner;
	Signal::DelayLine<double, 8> line;
	double output = 0.0;
	while (tuner.State() == Tuning::RelayState::running) {
		const Tuning::RelayOutput<double> step = tuner.Step(-output);
		output = PlantStep(output, line, step.command);
	}
	VHAL_CHECK(tuner.State() == Tuning::RelayState::done);

	const Tuning::Ultimate<double> result = tuner.Result();
	const double expectedGain = (4.0 / pi) * (relayAmplitude / orbitAmplitude);
	VHAL_CHECK(std::fabs(result.period - static_cast<double>(orbitPeriod)) <= 1e-9);
	VHAL_CHECK(std::fabs(result.gain - expectedGain) <= 1e-9 * expectedGain);
	VHAL_CHECK(result.quality <= 1e-9);

	// The sign convention: the measurement is the error, setpoint minus output. Fed the deviation instead, the same positive plant drives
	// its output further up, the relay never switches low, and the run ends as a timeout with no result.
	Tuner deviationTuner;
	Signal::DelayLine<double, 8> deviationLine;
	double deviationOutput = 0.0;
	while (deviationTuner.State() == Tuning::RelayState::running) {
		const Tuning::RelayOutput<double> step = deviationTuner.Step(deviationOutput);
		deviationOutput = PlantStep(deviationOutput, deviationLine, step.command);
	}
	VHAL_CHECK(deviationTuner.State() == Tuning::RelayState::timeout);

	return VhalCheck::Finish("TestRelayClosedLoop");
}
